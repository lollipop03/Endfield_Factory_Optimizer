/** @file CompactorSAPerturb.cpp - Simulated Annealing perturbation moves and batch execution loop. */
#include "optimizer/CompactorSA.h"
#include "optimizer/CompactorSAInternal.h"
#include "core/Debug.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/Router.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <unordered_set>
#include <utility>

using CompactorSADetail::computeRouteMetrics;

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !nets || !grid) return;
    if (temperature < config.minTemperature) {
        stopAndRestoreBest();
        return;
    }

    int n = (int)currentState.nodes.size();
    if (n == 0) return;

    if (!stWorkerSynced_) {
        std::shared_lock<std::shared_mutex> lock(stateMutex_);
        stWorkerState_.copyFrom(currentState);
        stWorkerState_.portCache.clear();
        stWorkerSynced_ = true;
    }

    const auto sliceStart = std::chrono::steady_clock::now();
    constexpr auto kMaxSlice = std::chrono::milliseconds(12);
    bool anyAccepted = false;

    for (int step = 0; step < stepsPerFrame; step++) {
        const bool accepted = perturbLocal(stWorkerState_, temperature, rng_, nullptr, /*syncRoutingOut=*/false);
        if (accepted) {
            anyAccepted = true;
            // Sync routing & update best states immediately only when improving best/valid records.
            const bool mightImproveBest = bestState.nodes.empty() || stWorkerState_.energy < bestState.energy;
            const bool mightImproveValid = stWorkerState_.isValid() &&
                (bestValidState.nodes.empty() ||
                 (stWorkerState_.gridW * stWorkerState_.gridH) < (bestValidState.gridW * bestValidState.gridH) ||
                 ((stWorkerState_.gridW * stWorkerState_.gridH) == (bestValidState.gridW * bestValidState.gridH) &&
                  stWorkerState_.energy < bestValidState.energy));
            if (mightImproveBest || mightImproveValid) {
                if (stWorkerState_.incRouter.isInitialized()) {
                    stWorkerState_.routing = stWorkerState_.incRouter.routes();
                }
                std::unique_lock<std::shared_mutex> lock(stateMutex_);
                updateBestStatesUnlocked(stWorkerState_);
            }
        }
        temperature *= config.coolingRate;
        iterationCount++;

        if (temperature < config.minTemperature) {
            if (anyAccepted) {
                if (stWorkerState_.incRouter.isInitialized()) {
                    stWorkerState_.routing = stWorkerState_.incRouter.routes();
                }
                std::unique_lock<std::shared_mutex> lock(stateMutex_);
                currentState.copyFrom(stWorkerState_);
                updateBestStatesUnlocked(currentState);
                anyAccepted = false;
            }
            stopAndRestoreBest();
            break;
        }

        // Keep GUI responsive by avoiding long single-frame SA batches.
        if ((step & 15) == 15 && (std::chrono::steady_clock::now() - sliceStart) >= kMaxSlice) {
            break;
        }
    }

    if (anyAccepted) {
        if (stWorkerState_.incRouter.isInitialized()) {
            stWorkerState_.routing = stWorkerState_.incRouter.routes();
        }
        std::unique_lock<std::shared_mutex> lock(stateMutex_);
        currentState.copyFrom(stWorkerState_);
        updateBestStatesUnlocked(currentState);
    }
}

bool CompactorSA::perturbLocal(ThreadState& state, float T, std::mt19937& localRng,
                               RouteCache* routeCacheOverride,
                               bool syncRoutingOut) {
    int gridW = -1;
    int gridH = -1;
    {
        std::shared_lock<std::shared_mutex> gridReadLock(stateMutex_);
        if (grid) {
            gridW = grid->width;
            gridH = grid->height;
        }
    }
    const bool hasGrid = (gridW > 0 && gridH > 0);
    FixedOutlineGrid localGrid = hasGrid ? FixedOutlineGrid(gridW, gridH) : FixedOutlineGrid();

    const int n = static_cast<int>(state.nodes.size());
    if (n == 0 || movableIndices_.empty()) return false;
    const auto& movable = movableIndices_;

    // Ensure worker's incremental router is synchronized with current pre-move layout state.
    RouterOptions routerOpts;
    routerOpts.bendWeight = static_cast<float>(config.zeta);
    routerOpts.enableDynamicPorts = config.enableDynamicPorts;
    const bool useIncRouter = hasGrid && nets && !nets->empty() && routeCacheOverride == nullptr;
    if (useIncRouter && !state.incRouter.matchesConfig(localGrid.width, localGrid.height,
                                                       state.nodes.size(), nets->size(),
                                                       routerOpts.bendWeight,
                                                       routerOpts.enableDynamicPorts)) {
        if (state.routing.size() == nets->size() &&
            state.gridW == localGrid.width && state.gridH == localGrid.height) {
            state.incRouter.syncFromRoutes(state.nodes, *nets, state.routing,
                                           localGrid.width, localGrid.height, routerOpts);
        } else {
            state.incRouter.rebuildFull(state.nodes, *nets, localGrid.width, localGrid.height,
                                        routerOpts, state.routerWorkspace);
            state.routing = state.incRouter.routes();
        }
    }

    std::uniform_int_distribution<int> movableDist(0, static_cast<int>(movable.size()) - 1);
    std::uniform_int_distribution<int> actionDist(0, 2);
    int action = actionDist(localRng);

    const int movablePosA = movableDist(localRng);
    const int idxA = movable[movablePosA];
    int idxB = idxA;

    if (action == 0) {
        if (movable.size() < 2) {
            action = 2; // Fall back to MOVE when fewer than two nodes are movable
        } else {
            std::uniform_int_distribution<int> otherDist(0, static_cast<int>(movable.size()) - 2);
            int movablePosB = otherDist(localRng);
            if (movablePosB >= movablePosA) ++movablePosB;
            idxB = movable[movablePosB];
        }
    }

    FacilityNode oldNodeA = state.nodes[idxA];
    FacilityNode oldNodeB = state.nodes[idxB];

    auto calcLocalOverlapForNode = [&](const FacilityNode& node, int skipIdx) {
        int area = 0;
        for (int i = 0; i < (int)state.nodes.size(); i++) {
            if (i == skipIdx) continue;
            area += node.overlapArea(state.nodes[i]);
        }
        return area;
    };

    int oldOverlapA = calcLocalOverlapForNode(oldNodeA, idxA);
    
    int oldOverlapB = 0;
    if (action == 0 && idxA != idxB) {
        oldOverlapB = calcLocalOverlapForNode(oldNodeB, idxB);
    }

#ifdef DEBUG_OUTPUT
    const char* actionName = (action == 0) ? "SWAP" : (action == 1) ? "ROTATE" : "MOVE";
#endif
    
    switch (action) {
        case 0: {
            // Swap positions of two random nodes
            if (idxA != idxB) {
                std::swap(state.nodes[idxA].x, state.nodes[idxB].x);
                std::swap(state.nodes[idxA].y, state.nodes[idxB].y);
                state.nodes[idxA].invalidatePortCache();
                state.nodes[idxB].invalidatePortCache();
            } else return false;
            break;
        }
        case 1: {
            state.nodes[idxA].rotation = (state.nodes[idxA].rotation + 90) % 360;
            state.nodes[idxA].invalidatePortCache();
            break;
        }
        case 2: {
            std::uniform_int_distribution<int> xDist(-2, localGrid.width + 4);
            std::uniform_int_distribution<int> yDist(-2, localGrid.height + 4);

            if (ioLineConfig && isLoaderOrUnloaderType(state.nodes[idxA].typeId)) {
                std::vector<OptimizerGeometry::PoseCandidate> ioCandidates;
                std::unordered_set<int64_t> seen;
                seen.reserve(128);

                auto addCandidate = [&](int x, int y, int rot) {
                    const int w = (rot == 90 || rot == 270) ? state.nodes[idxA].baseH : state.nodes[idxA].baseW;
                    const int h = (rot == 90 || rot == 270) ? state.nodes[idxA].baseW : state.nodes[idxA].baseH;
                    if (localGrid.width > 0 && (x < 0 || x + w > localGrid.width)) return;
                    if (localGrid.height > 0 && (y < 0 || y + h > localGrid.height)) return;
                    const int64_t key = ((static_cast<int64_t>(x) & 0xFFFF) << 32) ^
                                        ((static_cast<int64_t>(y) & 0xFFFF) << 16) ^
                                        (static_cast<int64_t>(rot) & 0xFFFF);
                    if (seen.insert(key).second) {
                        ioCandidates.push_back({x, y, rot});
                    }
                };

                if (!ioLineConfig->isWolong()) {
                    const int longSide = std::max(state.nodes[idxA].baseW, state.nodes[idxA].baseH);
                    if (ioLineConfig->northLength() > 0) {
                        const int northRot = OptimizerGeometry::preferredValleyRotation(state.nodes[idxA], /*isNorth=*/true);
                        const int len = std::min(ioLineConfig->northLength(), localGrid.width);
                        const int maxX = len - longSide;
                        for (int x = 0; x <= maxX; ++x) {
                            addCandidate(x, 0, northRot);
                        }
                    }

                    if (ioLineConfig->westLength() > 0) {
                        const int westRot = OptimizerGeometry::preferredValleyRotation(state.nodes[idxA], /*isNorth=*/false);
                        const int len = std::min(ioLineConfig->westLength(), localGrid.height);
                        const int maxY = len - longSide;
                        for (int y = 0; y <= maxY; ++y) {
                            addCandidate(0, y, westRot);
                        }
                    }
                } else {
                    const auto wolongCandidates = OptimizerGeometry::collectWolongLoaderMoveCandidates(state.nodes[idxA], state.nodes);
                    for (const auto& p : wolongCandidates) {
                        addCandidate(p.x, p.y, p.rotation);
                    }
                }

                if (!ioCandidates.empty()) {
                    std::uniform_int_distribution<int> ioDist(0, static_cast<int>(ioCandidates.size()) - 1);
                    const auto selected = ioCandidates[ioDist(localRng)];
                    state.nodes[idxA].x = selected.x;
                    state.nodes[idxA].y = selected.y;
                    state.nodes[idxA].rotation = selected.rotation;
                } else {
                    state.nodes[idxA].x = xDist(localRng);
                    state.nodes[idxA].y = yDist(localRng);
                }
            } else if (ioLineConfig && ioLineConfig->isWolong() && isDepotBusSectionType(state.nodes[idxA].typeId)) {
                std::uniform_int_distribution<int> snapRoll(0, 3);
                const auto busCandidates = (snapRoll(localRng) != 0)
                    ? OptimizerGeometry::collectWolongBusSectionMoveCandidates(
                          state.nodes[idxA], state.nodes, localGrid.width, localGrid.height)
                    : std::vector<OptimizerGeometry::PoseCandidate>{};
                if (!busCandidates.empty()) {
                    std::uniform_int_distribution<int> busDist(0, static_cast<int>(busCandidates.size()) - 1);
                    const auto selected = busCandidates[busDist(localRng)];
                    state.nodes[idxA].x = selected.x;
                    state.nodes[idxA].y = selected.y;
                    state.nodes[idxA].rotation = selected.rotation;
                } else {
                    state.nodes[idxA].x = xDist(localRng);
                    state.nodes[idxA].y = yDist(localRng);
                }
            } else if (ioLineConfig && ioLineConfig->isWolong() && isExternalFluidExtractorType(state.nodes[idxA].typeId)) {
                const auto pumpCandidates = OptimizerGeometry::collectWolongWaterPumpMoveCandidates(
                    state.nodes[idxA], localGrid.width, localGrid.height, *ioLineConfig);
                if (!pumpCandidates.empty()) {
                    std::uniform_int_distribution<int> pumpDist(0, static_cast<int>(pumpCandidates.size()) - 1);
                    const auto selected = pumpCandidates[pumpDist(localRng)];
                    state.nodes[idxA].x = selected.x;
                    state.nodes[idxA].y = selected.y;
                    state.nodes[idxA].rotation = selected.rotation;
                } else {
                    state.nodes[idxA].x = xDist(localRng);
                    state.nodes[idxA].y = yDist(localRng);
                }
            } else {
                state.nodes[idxA].x = xDist(localRng);
                state.nodes[idxA].y = yDist(localRng);
            }
            state.nodes[idxA].invalidatePortCache();
            break;
        }
    }

    auto invalidatePortCacheForNodeIdx = [&](int nodeIdx) {
        if (config.useSimplifiedWireLength || nodeIdx < 0 ||
            nodeIdx >= static_cast<int>(nodeIdxToNets_.size())) {
            return;
        }
        // Invalidate nets attached to nodeIdx and any peer nets sharing their opposite endpoints.
        for (int netIdx : nodeIdxToNets_[nodeIdx]) {
            state.portCache.invalidateNet(netIdx);
            if (netIdx >= 0 && netIdx < static_cast<int>(mappedNetIndices_.size())) {
                const auto& endpoints = mappedNetIndices_[netIdx];
                const int peerIdx = (endpoints.first == nodeIdx) ? endpoints.second : endpoints.first;
                if (peerIdx >= 0 && peerIdx < static_cast<int>(nodeIdxToNets_.size())) {
                    for (int peerNet : nodeIdxToNets_[peerIdx]) {
                        state.portCache.invalidateNet(peerNet);
                    }
                }
            }
        }
    };

    invalidatePortCacheForNodeIdx(idxA);
    if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);

    int newOverlapA = calcLocalOverlapForNode(state.nodes[idxA], idxA);
    int newOverlapB = 0;
    
    if (action == 0 && idxA != idxB) {
        newOverlapB = calcLocalOverlapForNode(state.nodes[idxB], idxB);
        int oldABOverlap = oldNodeA.overlapArea(oldNodeB);
        int newABOverlap = state.nodes[idxA].overlapArea(state.nodes[idxB]);
        oldOverlapA -= oldABOverlap;
        newOverlapA -= newABOverlap;
    }

    int nextOverlap = state.curOverlap - oldOverlapA + newOverlapA - oldOverlapB + newOverlapB;

    const bool isWolong = (ioLineConfig != nullptr && ioLineConfig->isWolong());
    const bool sameGridAsState = (hasGrid && state.gridW == localGrid.width && state.gridH == localGrid.height);
    int nextOOB = 0;
    if (sameGridAsState) {
        auto nodeOOB = [&](const FacilityNode& node) noexcept -> int {
            if (isWolong && isExternalFluidExtractorType(node.typeId)) return 0;
            return localGrid.calcOutOfBoundsPenalty(node);
        };
        nextOOB = state.curOOB - nodeOOB(oldNodeA) + nodeOOB(state.nodes[idxA]);
        if (action == 0 && idxA != idxB) {
            nextOOB += -nodeOOB(oldNodeB) + nodeOOB(state.nodes[idxB]);
        }
    } else if (hasGrid) {
        nextOOB = localGrid.calcOutOfBoundsPenalty(state.nodes, ioLineConfig);
    }

    int nextWireLen = 0;
    if (config.useSimplifiedWireLength &&
        static_cast<int>(nodeIdxToNets_.size()) == n &&
        mappedNetTransports_.size() == mappedNetIndices_.size()) {
        auto manhattan = [](const FacilityNode& a, const FacilityNode& b) noexcept -> int {
            return std::abs(a.x - b.x) + std::abs(a.y - b.y);
        };
        int wireDelta = 0;
        const bool isSwap = (action == 0 && idxA != idxB);
        for (int netIdx : nodeIdxToNets_[idxA]) {
            if (mappedNetTransports_[netIdx] == TransportKind::UndergroundConduit) continue;
            const auto [sIdx, dIdx] = mappedNetIndices_[netIdx];
            if (isSwap && ((sIdx == idxA && dIdx == idxB) || (sIdx == idxB && dIdx == idxA))) {
                continue; // Swapping both endpoints preserves |xA-xB| + |yA-yB|.
            }
            const int peerIdx = (sIdx == idxA) ? dIdx : sIdx;
            const auto& peer = state.nodes[peerIdx];
            wireDelta += manhattan(state.nodes[idxA], peer) - manhattan(oldNodeA, peer);
        }
        if (isSwap) {
            for (int netIdx : nodeIdxToNets_[idxB]) {
                if (mappedNetTransports_[netIdx] == TransportKind::UndergroundConduit) continue;
                const auto [sIdx, dIdx] = mappedNetIndices_[netIdx];
                if ((sIdx == idxA && dIdx == idxB) || (sIdx == idxB && dIdx == idxA)) continue;
                const int peerIdx = (sIdx == idxB) ? dIdx : sIdx;
                const auto& peer = state.nodes[peerIdx];
                wireDelta += manhattan(state.nodes[idxB], peer) - manhattan(oldNodeB, peer);
            }
        }
        nextWireLen = state.curWireLen + wireDelta;
    } else {
        // Use thread-local portCache from state to avoid data races in MT mode
        nextWireLen = calcActiveWireLength(state.nodes, &state.portCache);
    }

    int nextPower = state.curPowerPenalty;
    if (static_cast<int>(nodePowerReach_.size()) == n &&
        static_cast<int>(nodeConsumesPower_.size()) == n) {
        const bool movedPylon = (nodePowerReach_[idxA] > 0) ||
                                (action == 0 && idxA != idxB && nodePowerReach_[idxB] > 0);
        if (movedPylon) {
            nextPower = calcPowerPenaltyFast(state.nodes);
        } else {
            int powerDelta = 0;
            if (nodeConsumesPower_[idxA]) {
                const bool wasPowered = isNodePoweredFast(oldNodeA, state.nodes);
                const bool nowPowered = isNodePoweredFast(state.nodes[idxA], state.nodes);
                powerDelta += (wasPowered ? 1 : 0) - (nowPowered ? 1 : 0);
            }
            if (action == 0 && idxA != idxB && nodeConsumesPower_[idxB]) {
                const bool wasPowered = isNodePoweredFast(oldNodeB, state.nodes);
                const bool nowPowered = isNodePoweredFast(state.nodes[idxB], state.nodes);
                powerDelta += (wasPowered ? 1 : 0) - (nowPowered ? 1 : 0);
            }
            nextPower = state.curPowerPenalty + powerDelta;
        }
    } else {
        nextPower = calcPowerPenalty(state.nodes);
    }

    int nextIOLine = state.curIOLinePenalty;
    if (!ioLineConfig) {
        nextIOLine = 0;
    } else if (!isWolong && !hasConduitNets_ &&
               static_cast<int>(nodeIsLoaderOrUnloader_.size()) == n) {
        int ioDelta = 0;
        if (nodeIsLoaderOrUnloader_[idxA]) {
            ioDelta += calcSingleValleyIOPenalty(state.nodes[idxA]) - calcSingleValleyIOPenalty(oldNodeA);
        }
        if (action == 0 && idxA != idxB && nodeIsLoaderOrUnloader_[idxB]) {
            ioDelta += calcSingleValleyIOPenalty(state.nodes[idxB]) - calcSingleValleyIOPenalty(oldNodeB);
        }
        nextIOLine = state.curIOLinePenalty + ioDelta;
    } else if (isWolong && sameGridAsState && static_cast<int>(nodeIsWolongIOMember_.size()) == n) {
        const bool touchesWolongIO = (nodeIsWolongIOMember_[idxA] != 0) ||
                                     (action == 0 && idxA != idxB && nodeIsWolongIOMember_[idxB] != 0);
        if (touchesWolongIO) {
            nextIOLine = calcIOLinePenalty(state.nodes, localGrid.width, localGrid.height);
        }
    } else {
        nextIOLine = calcIOLinePenalty(state.nodes, localGrid.width, localGrid.height);
    }

    const int64_t baseNextEnergy =
        static_cast<int64_t>(config.alpha) * nextWireLen +
        static_cast<int64_t>(config.beta) * nextOverlap +
        static_cast<int64_t>(config.gamma) * nextOOB +
        static_cast<int64_t>(config.theta) * nextPower +
        static_cast<int64_t>(config.iota) * nextIOLine;

    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    const float acceptRoll = prob(localRng);

    // Exact lazy Metropolis pre-filter: since routing energy >= 0, if baseNextEnergy alone
    // fails the Metropolis acceptance test for this roll, no routing outcome can accept it.
    int64_t maxRoutingBudget = std::numeric_limits<int64_t>::max();
    if (T > 0.0f && acceptRoll > 0.0f) {
        const double invScale = 1.0 / (static_cast<double>(T) * PENALTY_SCALE);
        if (baseNextEnergy > state.energy) {
            const double baseDelta = static_cast<double>(baseNextEnergy - state.energy);
            if (static_cast<double>(acceptRoll) >= std::exp(-baseDelta * invScale)) {
                state.nodes[idxA] = oldNodeA;
                if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
                invalidatePortCacheForNodeIdx(idxA);
                if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);
                return false;
            }
        }
        const double slack = -static_cast<double>(T) * PENALTY_SCALE * std::log(static_cast<double>(acceptRoll));
        if (state.energy < std::numeric_limits<int64_t>::max() / 2 && slack < 1e15) {
            const int64_t maxAcceptTotal = state.energy + static_cast<int64_t>(std::ceil(slack)) + 1;
            maxRoutingBudget = maxAcceptTotal - baseNextEnergy;
        }
    } else if (T <= 0.0f && acceptRoll >= 0.0f) {
        if (baseNextEnergy > state.energy) {
            state.nodes[idxA] = oldNodeA;
            if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
            invalidatePortCacheForNodeIdx(idxA);
            if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);
            return false;
        }
        if (state.energy < std::numeric_limits<int64_t>::max() / 2) {
            maxRoutingBudget = state.energy - baseNextEnergy;
        }
    }

    int nextUnrouted = 0;
    int nextBends = 0;
    std::vector<RoutedNet> fallbackRoutes;

    if (useIncRouter) {
        const int changedIndices[2] = {idxA, idxB};
        const FacilityNode oldNodes[2] = {oldNodeA, oldNodeB};
        const int changedCount = (action == 0 && idxA != idxB) ? 2 : 1;
        const bool allowFallback = (nextOverlap == 0 && nextOOB == 0);
        const auto incRes = state.incRouter.evaluateMove(state.nodes, *nets,
                                                         changedIndices, oldNodes, changedCount,
                                                         allowFallback, state.routerWorkspace,
                                                         maxRoutingBudget,
                                                         config.epsilon, config.zeta,
                                                         /*allowOnlineAStarCap=*/!allowFallback);
        nextUnrouted = incRes.unrouted;
        nextBends = incRes.bends;
    } else if (hasGrid && nets && !nets->empty()) {
        std::vector<int> changedNodeIndices;
        changedNodeIndices.push_back(idxA);
        if (action == 0 && idxA != idxB) changedNodeIndices.push_back(idxB);

        if (routeCacheOverride != nullptr) {
            for (int nodeIdx : changedNodeIndices) {
                if (nodeIdx >= 0 && nodeIdx < static_cast<int>(nodeIdxToNets_.size())) {
                    for (int netIdx : nodeIdxToNets_[nodeIdx]) {
                        routeCacheOverride->invalidateNet(netIdx);
                    }
                }
            }
            fallbackRoutes = Router::routeAll(state.nodes, *nets, localGrid.width, localGrid.height,
                                              routerOpts, routeCacheOverride, &state.routerWorkspace);
        } else {
            fallbackRoutes = evaluateRoutesIncremental(state.nodes, localGrid.width, localGrid.height,
                                                       changedNodeIndices, &state.routerWorkspace);
        }
        computeRouteMetrics(fallbackRoutes, static_cast<int>(nets->size()), nextUnrouted, nextBends);
    }

    int64_t nextEnergy = baseNextEnergy +
                         static_cast<int64_t>(config.epsilon) * nextUnrouted +
                         static_cast<int64_t>(config.zeta) * nextBends;

    int64_t deltaE = nextEnergy - state.energy;

    bool accepted = false;
    if (deltaE <= 0 || acceptRoll < std::exp(-deltaE / (T * PENALTY_SCALE))) {
        accepted = true;
        if (useIncRouter) {
            state.incRouter.commitPendingMove();
            if (syncRoutingOut) {
                state.routing = state.incRouter.routes();
            }
        } else if (hasGrid && nets && !nets->empty()) {
            state.routing = std::move(fallbackRoutes);
        }
        state.energy = nextEnergy;
        state.curOverlap = nextOverlap;
        state.curOOB = nextOOB;
        state.curWireLen = nextWireLen;
        state.curUnrouted = nextUnrouted;
        state.curBends = nextBends;
        state.curPowerPenalty = nextPower;
        state.curIOLinePenalty = nextIOLine;
        state.gridW = hasGrid ? localGrid.width : -1;
        state.gridH = hasGrid ? localGrid.height : -1;
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | ACCEPTED | E: " << nextEnergy 
                  << " | T: " << T);
    } else {
        state.nodes[idxA] = oldNodeA;
        if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
        if (useIncRouter) {
            state.incRouter.rollbackPendingMove(state.nodes, *nets);
        }
        invalidatePortCacheForNodeIdx(idxA);
        if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | REJECTED | T: " << T);
    }
    return accepted;
}
