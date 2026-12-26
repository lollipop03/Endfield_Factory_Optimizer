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
#include <unordered_map>
#include <unordered_set>
#include <utility>

using CompactorSADetail::computeRouteMetrics;

namespace {

void removeNetFromList(std::vector<int>& list, int netIdx) {
    auto it = std::find(list.begin(), list.end(), netIdx);
    if (it != list.end()) {
        *it = list.back();
        list.pop_back();
    }
}

void addNetToList(std::vector<int>& list, int netIdx) {
    if (std::find(list.begin(), list.end(), netIdx) == list.end()) {
        list.push_back(netIdx);
    }
}

void invalidatePortCacheForThreadNode(CompactorSA::ThreadState& state,
                                      bool useSimplifiedWireLength,
                                      int nodeIdx) {
    if (useSimplifiedWireLength || nodeIdx < 0 ||
        nodeIdx >= static_cast<int>(state.nodeIdxToNets.size())) {
        return;
    }
    for (int netIdx : state.nodeIdxToNets[nodeIdx]) {
        state.portCache.invalidateNet(netIdx);
        if (netIdx >= 0 && netIdx < static_cast<int>(state.mappedNetIndices.size())) {
            const auto& endpoints = state.mappedNetIndices[netIdx];
            const int peerIdx = (endpoints.first == nodeIdx) ? endpoints.second : endpoints.first;
            if (peerIdx >= 0 && peerIdx < static_cast<int>(state.nodeIdxToNets.size())) {
                for (int peerNet : state.nodeIdxToNets[peerIdx]) {
                    state.portCache.invalidateNet(peerNet);
                }
            }
        }
    }
}

bool passesMetropolisPreFilter(int64_t curEnergy,
                               int64_t baseNextEnergy,
                               float T,
                               float acceptRoll,
                               int64_t& outMaxRoutingBudget) {
    outMaxRoutingBudget = std::numeric_limits<int64_t>::max();
    if (T > 0.0f && acceptRoll > 0.0f) {
        const double invScale = 1.0 / (static_cast<double>(T) * PENALTY_SCALE);
        if (baseNextEnergy > curEnergy) {
            const double baseDelta = static_cast<double>(baseNextEnergy - curEnergy);
            if (static_cast<double>(acceptRoll) >= std::exp(-baseDelta * invScale)) {
                return false;
            }
        }
        const double slack = -static_cast<double>(T) * PENALTY_SCALE * std::log(static_cast<double>(acceptRoll));
        if (curEnergy < std::numeric_limits<int64_t>::max() / 2 && slack < 1e15) {
            const int64_t maxAcceptTotal = curEnergy + static_cast<int64_t>(std::ceil(slack)) + 1;
            outMaxRoutingBudget = maxAcceptTotal - baseNextEnergy;
        }
    } else if (T <= 0.0f && acceptRoll >= 0.0f) {
        if (baseNextEnergy > curEnergy) {
            return false;
        }
        if (curEnergy < std::numeric_limits<int64_t>::max() / 2) {
            outMaxRoutingBudget = curEnergy - baseNextEnergy;
        }
    }
    return true;
}

} // namespace

void CompactorSA::rebuildThreadTopologyCache(ThreadState& state) const {
    const size_t nCount = state.nodes.size();
    const size_t mCount = state.nets.size();
    state.mappedNetIndices.assign(mCount, {-1, -1});
    state.mappedNetTransports.resize(mCount);
    state.nodeIdxToNets.assign(nCount, {});
    state.depotOutUsed.assign(nCount, 0);
    state.depotInUsed.assign(nCount, 0);

    std::unordered_map<int, int> idToIdx;
    idToIdx.reserve(nCount * 2 + 1);
    for (size_t i = 0; i < nCount; ++i) {
        idToIdx[state.nodes[i].id] = static_cast<int>(i);
    }

    for (size_t netIdx = 0; netIdx < mCount; ++netIdx) {
        const auto& net = state.nets[netIdx];
        state.mappedNetTransports[netIdx] = net.transport;
        auto itS = idToIdx.find(net.srcId);
        auto itD = idToIdx.find(net.dstId);
        if (itS != idToIdx.end() && itD != idToIdx.end()) {
            const int sIdx = itS->second;
            const int dIdx = itD->second;
            state.mappedNetIndices[netIdx] = {sIdx, dIdx};
            state.nodeIdxToNets[sIdx].push_back(static_cast<int>(netIdx));
            if (dIdx != sIdx) {
                state.nodeIdxToNets[dIdx].push_back(static_cast<int>(netIdx));
            }
            if (net.transport == TransportKind::Conveyor) {
                state.depotOutUsed[sIdx]++;
                state.depotInUsed[dIdx]++;
            }
        }
    }
    state.topologyCacheValid = true;
}

bool CompactorSA::tryDepotIOPoolMove(ThreadState& state,
                                     const FixedOutlineGrid& localGrid,
                                     bool hasGrid,
                                     float T,
                                     std::mt19937& localRng,
                                     RouteCache* routeCacheOverride,
                                     bool syncRoutingOut,
                                     bool useIncRouter,
                                     const RouterOptions& routerOpts,
                                     bool& outAttempted) {
    outAttempted = false;
    if (!config.enableDynamicPorts || state.nets.empty()) return false;
    const size_t nCount = state.nodes.size();
    if (nodeDepotOutCap_.size() != nCount || nodeDepotInCap_.size() != nCount) return false;

    const bool hasOutPool = depotOutputProviderIndices_.size() >= 2;
    const bool hasInPool = depotInputSinkIndices_.size() >= 2;
    if (!hasOutPool && !hasInPool) return false;

    std::vector<int> depotSrcNets;
    std::vector<int> depotDstNets;
    depotSrcNets.reserve(state.nets.size());
    depotDstNets.reserve(state.nets.size());
    for (size_t i = 0; i < state.nets.size(); ++i) {
        if (state.nets[i].transport != TransportKind::Conveyor) continue;
        const auto [sIdx, dIdx] = state.mappedNetIndices[i];
        if (sIdx < 0 || dIdx < 0) continue;
        if (hasOutPool && nodeDepotOutCap_[sIdx] > 0) depotSrcNets.push_back(static_cast<int>(i));
        if (hasInPool && nodeDepotInCap_[dIdx] > 0) depotDstNets.push_back(static_cast<int>(i));
    }
    if (depotSrcNets.empty() && depotDstNets.empty()) return false;

    bool useOutputSide = !depotSrcNets.empty();
    if (!depotSrcNets.empty() && !depotDstNets.empty()) {
        std::uniform_int_distribution<int> coin(0, 1);
        useOutputSide = (coin(localRng) == 0);
    }

    const auto& sideNets = useOutputSide ? depotSrcNets : depotDstNets;
    const auto& poolNodes = useOutputSide ? depotOutputProviderIndices_ : depotInputSinkIndices_;
    const auto& poolCaps = useOutputSide ? nodeDepotOutCap_ : nodeDepotInCap_;
    auto& poolUsed = useOutputSide ? state.depotOutUsed : state.depotInUsed;

    std::uniform_int_distribution<int> netPick(0, static_cast<int>(sideNets.size()) - 1);
    const int netA = sideNets[netPick(localRng)];
    const auto [oldSrcA, oldDstA] = state.mappedNetIndices[netA];
    const int curDepotA = useOutputSide ? oldSrcA : oldDstA;
    const int fixedOtherA = useOutputSide ? oldDstA : oldSrcA;

    std::vector<int> reassignTargets;
    reassignTargets.reserve(poolNodes.size());
    for (int candIdx : poolNodes) {
        if (candIdx == curDepotA || candIdx == fixedOtherA) continue;
        if (poolUsed[candIdx] < poolCaps[candIdx]) {
            reassignTargets.push_back(candIdx);
        }
    }

    std::vector<int> swapPartners;
    swapPartners.reserve(sideNets.size());
    for (int candNet : sideNets) {
        if (candNet == netA) continue;
        const auto [sB, dB] = state.mappedNetIndices[candNet];
        const int curDepotB = useOutputSide ? sB : dB;
        const int fixedOtherB = useOutputSide ? dB : sB;
        if (curDepotB == curDepotA) continue;
        if (curDepotB == fixedOtherA || curDepotA == fixedOtherB) continue;
        swapPartners.push_back(candNet);
    }

    if (reassignTargets.empty() && swapPartners.empty()) return false;
    outAttempted = true;

    bool doSwap = reassignTargets.empty();
    if (!reassignTargets.empty() && !swapPartners.empty()) {
        std::uniform_int_distribution<int> modeCoin(0, 1);
        doSwap = (modeCoin(localRng) == 1);
    }

    int changedNetIndices[2] = {netA, -1};
    LogicNet oldNets[2];
    std::pair<int, int> oldPairs[2];
    std::pair<int, int> newPairs[2];
    int changedCount = 1;

    oldNets[0] = state.nets[netA];
    oldPairs[0] = {oldSrcA, oldDstA};

    if (!doSwap) {
        std::uniform_int_distribution<int> tDist(0, static_cast<int>(reassignTargets.size()) - 1);
        const int newDepotA = reassignTargets[tDist(localRng)];
        if (useOutputSide) {
            state.nets[netA].srcId = state.nodes[newDepotA].id;
            state.nets[netA].srcPortIdx = -1;
            newPairs[0] = {newDepotA, oldDstA};
        } else {
            state.nets[netA].dstId = state.nodes[newDepotA].id;
            state.nets[netA].dstPortIdx = -1;
            newPairs[0] = {oldSrcA, newDepotA};
        }
        poolUsed[curDepotA]--;
        poolUsed[newDepotA]++;
        removeNetFromList(state.nodeIdxToNets[curDepotA], netA);
        addNetToList(state.nodeIdxToNets[newDepotA], netA);
        state.mappedNetIndices[netA] = newPairs[0];
    } else {
        std::uniform_int_distribution<int> pDist(0, static_cast<int>(swapPartners.size()) - 1);
        const int netB = swapPartners[pDist(localRng)];
        const auto [oldSrcB, oldDstB] = state.mappedNetIndices[netB];
        const int curDepotB = useOutputSide ? oldSrcB : oldDstB;
        changedNetIndices[1] = netB;
        changedCount = 2;
        oldNets[1] = state.nets[netB];
        oldPairs[1] = {oldSrcB, oldDstB};

        if (useOutputSide) {
            state.nets[netA].srcId = state.nodes[curDepotB].id;
            state.nets[netA].srcPortIdx = -1;
            state.nets[netB].srcId = state.nodes[curDepotA].id;
            state.nets[netB].srcPortIdx = -1;
            newPairs[0] = {curDepotB, oldDstA};
            newPairs[1] = {curDepotA, oldDstB};
        } else {
            state.nets[netA].dstId = state.nodes[curDepotB].id;
            state.nets[netA].dstPortIdx = -1;
            state.nets[netB].dstId = state.nodes[curDepotA].id;
            state.nets[netB].dstPortIdx = -1;
            newPairs[0] = {oldSrcA, curDepotB};
            newPairs[1] = {oldSrcB, curDepotA};
        }
        removeNetFromList(state.nodeIdxToNets[curDepotA], netA);
        removeNetFromList(state.nodeIdxToNets[curDepotB], netB);
        addNetToList(state.nodeIdxToNets[curDepotB], netA);
        addNetToList(state.nodeIdxToNets[curDepotA], netB);
        state.mappedNetIndices[netA] = newPairs[0];
        state.mappedNetIndices[netB] = newPairs[1];
    }

    auto invalidateTouchedPorts = [&]() {
        if (config.useSimplifiedWireLength) return;
        for (int k = 0; k < changedCount; ++k) {
            state.portCache.invalidateNet(changedNetIndices[k]);
            invalidatePortCacheForThreadNode(state, false, oldPairs[k].first);
            invalidatePortCacheForThreadNode(state, false, oldPairs[k].second);
            invalidatePortCacheForThreadNode(state, false, newPairs[k].first);
            invalidatePortCacheForThreadNode(state, false, newPairs[k].second);
        }
    };

    auto rollbackTopology = [&]() {
        for (int k = changedCount - 1; k >= 0; --k) {
            const int nIdx = changedNetIndices[k];
            const int oldDepot = useOutputSide ? oldPairs[k].first : oldPairs[k].second;
            const int newDepot = useOutputSide ? newPairs[k].first : newPairs[k].second;
            removeNetFromList(state.nodeIdxToNets[newDepot], nIdx);
            addNetToList(state.nodeIdxToNets[oldDepot], nIdx);
            state.mappedNetIndices[nIdx] = oldPairs[k];
            state.nets[nIdx] = oldNets[k];
        }
        if (!doSwap) {
            const int oldDepot = useOutputSide ? oldPairs[0].first : oldPairs[0].second;
            const int newDepot = useOutputSide ? newPairs[0].first : newPairs[0].second;
            poolUsed[newDepot]--;
            poolUsed[oldDepot]++;
        }
        invalidateTouchedPorts();
    };

    invalidateTouchedPorts();

    int nextWireLen = 0;
    if (config.useSimplifiedWireLength) {
        auto manhattan = [](const FacilityNode& a, const FacilityNode& b) noexcept -> int {
            return std::abs(a.x - b.x) + std::abs(a.y - b.y);
        };
        int wireDelta = 0;
        for (int k = 0; k < changedCount; ++k) {
            wireDelta += manhattan(state.nodes[newPairs[k].first], state.nodes[newPairs[k].second]) -
                         manhattan(state.nodes[oldPairs[k].first], state.nodes[oldPairs[k].second]);
        }
        nextWireLen = state.curWireLen + wireDelta;
    } else {
        nextWireLen = calcWireLengthMapped(state.nodes, state.mappedNetIndices,
                                           state.mappedNetTransports, &state.portCache);
    }

    const bool sameGridAsState = (hasGrid && state.gridW == localGrid.width && state.gridH == localGrid.height);
    const int nextOverlap = state.curOverlap;
    const int nextOOB = sameGridAsState
        ? state.curOOB
        : (hasGrid ? localGrid.calcOutOfBoundsPenalty(state.nodes, ioLineConfig) : 0);
    const int nextPower = state.curPowerPenalty;
    const int nextIOLine = sameGridAsState
        ? state.curIOLinePenalty
        : calcIOLinePenalty(state.nodes, state.nets, localGrid.width, localGrid.height);

    const int64_t baseNextEnergy =
        static_cast<int64_t>(config.alpha) * nextWireLen +
        static_cast<int64_t>(config.beta) * nextOverlap +
        static_cast<int64_t>(config.gamma) * nextOOB +
        static_cast<int64_t>(config.theta) * nextPower +
        static_cast<int64_t>(config.iota) * nextIOLine;

    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    const float acceptRoll = prob(localRng);

    int64_t maxRoutingBudget = std::numeric_limits<int64_t>::max();
    if (!passesMetropolisPreFilter(state.energy, baseNextEnergy, T, acceptRoll, maxRoutingBudget)) {
        rollbackTopology();
        return false;
    }

    int nextUnrouted = 0;
    int nextBends = 0;
    std::vector<RoutedNet> fallbackRoutes;

    if (useIncRouter) {
        const bool allowFallback = (nextOverlap == 0 && nextOOB == 0);
        const auto incRes = state.incRouter.evaluateNetEndpointMove(
            state.nodes, state.nets, changedNetIndices, changedCount,
            allowFallback, state.routerWorkspace,
            maxRoutingBudget, config.epsilon, config.zeta,
            /*allowOnlineAStarCap=*/!allowFallback);
        nextUnrouted = incRes.unrouted;
        nextBends = incRes.bends;
    } else if (config.epsilon > 0 && hasGrid && !state.nets.empty()) {
        if (routeCacheOverride != nullptr) {
            for (int k = 0; k < changedCount; ++k) {
                routeCacheOverride->invalidateNet(changedNetIndices[k]);
            }
            fallbackRoutes = Router::routeAll(state.nodes, state.nets, localGrid.width, localGrid.height,
                                              routerOpts, routeCacheOverride, &state.routerWorkspace);
        } else {
            std::lock_guard<std::mutex> lock(routeCacheMutex_);
            for (int k = 0; k < changedCount; ++k) {
                routeCache_.invalidateNet(changedNetIndices[k]);
            }
            fallbackRoutes = Router::routeAll(state.nodes, state.nets, localGrid.width, localGrid.height,
                                              routerOpts, &routeCache_, &state.routerWorkspace);
        }
        computeRouteMetrics(fallbackRoutes, static_cast<int>(state.nets.size()), nextUnrouted, nextBends);
    }

    const int64_t nextEnergy = baseNextEnergy +
                               static_cast<int64_t>(config.epsilon) * nextUnrouted +
                               static_cast<int64_t>(config.zeta) * nextBends;
    const int64_t deltaE = nextEnergy - state.energy;

    if (deltaE <= 0 || acceptRoll < std::exp(-deltaE / (T * PENALTY_SCALE))) {
        if (useIncRouter) {
            state.incRouter.commitPendingMove();
            if (syncRoutingOut) {
                state.routing = state.incRouter.routes();
            }
        } else if (hasGrid && !state.nets.empty()) {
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
        return true;
    }

    rollbackTopology();
    if (useIncRouter) {
        state.incRouter.rollbackPendingMove(state.nodes, state.nets);
    }
    return false;
}

bool CompactorSA::tryWolongBusClusterMove(ThreadState& state,
                                          const FixedOutlineGrid& localGrid,
                                          bool hasGrid,
                                          float T,
                                          std::mt19937& localRng,
                                          RouteCache* routeCacheOverride,
                                          bool syncRoutingOut,
                                          bool useIncRouter,
                                          const RouterOptions& routerOpts,
                                          bool& outAttempted,
                                          int forcedPortIdx) {
    outAttempted = false;
    if (!ioLineConfig || !ioLineConfig->isWolong() || depotBusPortIndices_.empty() || !hasGrid) {
        return false;
    }

    int portIdx = forcedPortIdx;
    if (portIdx < 0) {
        std::uniform_int_distribution<int> pDist(0, static_cast<int>(depotBusPortIndices_.size()) - 1);
        portIdx = depotBusPortIndices_[pDist(localRng)];
    }

    const std::vector<int> cluster = OptimizerGeometry::collectWolongBusCluster(portIdx, state.nodes);
    if (cluster.size() <= 1) return false;
    return tryRigidClusterMove(state, cluster, localGrid, hasGrid, T, localRng,
                               routeCacheOverride, syncRoutingOut, useIncRouter, routerOpts, outAttempted);
}

bool CompactorSA::tryConnectedClusterMove(ThreadState& state,
                                          const FixedOutlineGrid& localGrid,
                                          bool hasGrid,
                                          float T,
                                          std::mt19937& localRng,
                                          RouteCache* routeCacheOverride,
                                          bool syncRoutingOut,
                                          bool useIncRouter,
                                          const RouterOptions& routerOpts,
                                          bool& outAttempted) {
    outAttempted = false;
    if (!hasGrid || movableIndices_.empty()) return false;
    const int n = static_cast<int>(state.nodes.size());
    auto eligible = [&](int idx) -> bool {
        if (idx < 0 || idx >= n) return false;
        if (state.nodes[idx].pinned) return false;
        if (idx < static_cast<int>(nodeIsLoaderOrUnloader_.size()) && nodeIsLoaderOrUnloader_[idx]) return false;
        if (idx < static_cast<int>(nodeIsWolongIOMember_.size()) && nodeIsWolongIOMember_[idx]) return false;
        return true;
    };

    std::uniform_int_distribution<int> seedDist(0, static_cast<int>(movableIndices_.size()) - 1);
    int seed = -1;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const int cand = movableIndices_[seedDist(localRng)];
        if (eligible(cand)) {
            seed = cand;
            break;
        }
    }
    if (seed < 0) return false;

    const int maxCluster = std::min(6, n);
    if (maxCluster < 2) return false;
    std::uniform_int_distribution<int> sizeDist(2, maxCluster);
    const int targetSize = sizeDist(localRng);
    std::vector<int> cluster;
    cluster.reserve(static_cast<size_t>(targetSize));
    cluster.push_back(seed);
    for (size_t qi = 0; qi < cluster.size() && static_cast<int>(cluster.size()) < targetSize; ++qi) {
        const int u = cluster[qi];
        if (u < 0 || u >= static_cast<int>(state.nodeIdxToNets.size())) continue;
        for (int netIdx : state.nodeIdxToNets[u]) {
            if (netIdx < 0 || netIdx >= static_cast<int>(state.mappedNetIndices.size())) continue;
            const auto [s, d] = state.mappedNetIndices[netIdx];
            const int peer = (s == u) ? d : s;
            if (!eligible(peer)) continue;
            if (std::find(cluster.begin(), cluster.end(), peer) != cluster.end()) continue;
            cluster.push_back(peer);
            if (static_cast<int>(cluster.size()) >= targetSize) break;
        }
    }
    if (cluster.size() <= 1) return false;
    return tryRigidClusterMove(state, cluster, localGrid, hasGrid, T, localRng,
                               routeCacheOverride, syncRoutingOut, useIncRouter, routerOpts, outAttempted);
}

bool CompactorSA::tryRigidClusterMove(ThreadState& state,
                                      const std::vector<int>& cluster,
                                      const FixedOutlineGrid& localGrid,
                                      bool hasGrid,
                                      float T,
                                      std::mt19937& localRng,
                                      RouteCache* routeCacheOverride,
                                      bool syncRoutingOut,
                                      bool useIncRouter,
                                      const RouterOptions& routerOpts,
                                      bool& outAttempted) {
    const int n = static_cast<int>(state.nodes.size());
    std::vector<uint8_t> inCluster(static_cast<size_t>(n), 0);
    int minX = std::numeric_limits<int>::max();
    int minY = std::numeric_limits<int>::max();
    int maxX = std::numeric_limits<int>::min();
    int maxY = std::numeric_limits<int>::min();

    bool allowRotate = (cluster.size() >= 2);
    for (int cIdx : cluster) {
        if (cIdx < 0 || cIdx >= n || state.nodes[cIdx].pinned) return false;
        inCluster[cIdx] = 1;
        const auto& nd = state.nodes[cIdx];
        if (allowRotate &&
            (isDepotBusPortType(nd.typeId) || isDepotBusType(nd.typeId) ||
             isLoaderOrUnloaderType(nd.typeId) || isExternalFluidExtractorType(nd.typeId))) {
            allowRotate = false;
        }
        minX = std::min(minX, nd.x);
        minY = std::min(minY, nd.y);
        maxX = std::max(maxX, nd.x + nd.getW());
        maxY = std::max(maxY, nd.y + nd.getH());
    }

    const int boxW = maxX - minX;
    const int boxH = maxY - minY;
    bool doRotate = false;
    if (allowRotate) {
        std::uniform_int_distribution<int> rotRoll(0, 3);
        doRotate = (rotRoll(localRng) == 0);
    }
    const int effW = doRotate ? boxH : boxW;
    const int effH = doRotate ? boxW : boxH;

    const int minDx = -minX;
    const int maxDx = localGrid.width - (minX + effW);
    const int minDy = -minY;
    const int maxDy = localGrid.height - (minY + effH);

    int dx = 0;
    int dy = 0;
    if (minDx <= maxDx && minDy <= maxDy) {
        std::uniform_int_distribution<int> modeRoll(0, 9);
        if (modeRoll(localRng) < 6) {
            const int loX = std::max(minDx, -4);
            const int hiX = std::min(maxDx, 4);
            const int loY = std::max(minDy, -4);
            const int hiY = std::min(maxDy, 4);
            std::uniform_int_distribution<int> dxDist(std::min(loX, hiX), std::max(loX, hiX));
            std::uniform_int_distribution<int> dyDist(std::min(loY, hiY), std::max(loY, hiY));
            dx = dxDist(localRng);
            dy = dyDist(localRng);
        } else {
            std::uniform_int_distribution<int> dxDist(minDx, maxDx);
            std::uniform_int_distribution<int> dyDist(minDy, maxDy);
            dx = dxDist(localRng);
            dy = dyDist(localRng);
        }
    } else {
        std::uniform_int_distribution<int> stepDist(-3, 3);
        dx = stepDist(localRng);
        dy = stepDist(localRng);
    }
    if (!doRotate && dx == 0 && dy == 0) return false;
    outAttempted = true;

    std::vector<FacilityNode> oldClusterNodes;
    oldClusterNodes.reserve(cluster.size());
    for (int cIdx : cluster) {
        const FacilityNode oldNd = state.nodes[cIdx];
        oldClusterNodes.push_back(oldNd);
        FacilityNode& nd = state.nodes[cIdx];
        if (doRotate) {
            nd.x = minX + (boxH - (oldNd.y - minY) - oldNd.getH()) + dx;
            nd.y = minY + (oldNd.x - minX) + dy;
            nd.rotation = (oldNd.rotation + 90) % 360;
        } else {
            nd.x += dx;
            nd.y += dy;
        }
        nd.invalidatePortCache();
    }

    auto invalidateClusterPorts = [&]() {
        if (config.useSimplifiedWireLength) return;
        for (int cIdx : cluster) {
            invalidatePortCacheForThreadNode(state, false, cIdx);
        }
    };
    auto restoreClusterNodes = [&]() {
        for (size_t k = 0; k < cluster.size(); ++k) {
            state.nodes[cluster[k]] = oldClusterNodes[k];
        }
        invalidateClusterPorts();
    };

    invalidateClusterPorts();

    // Rigid translation preserves all intra-cluster pairwise overlaps; only cross-cluster pairs change.
    int overlapDelta = 0;
    for (size_t k = 0; k < cluster.size(); ++k) {
        const int cIdx = cluster[k];
        for (int j = 0; j < n; ++j) {
            if (inCluster[j]) continue;
            overlapDelta += state.nodes[cIdx].overlapArea(state.nodes[j]) -
                            oldClusterNodes[k].overlapArea(state.nodes[j]);
        }
    }
    const int nextOverlap = state.curOverlap + overlapDelta;

    const bool sameGridAsState = (state.gridW == localGrid.width && state.gridH == localGrid.height);
    int nextOOB = 0;
    if (sameGridAsState) {
        int oobDelta = 0;
        for (size_t k = 0; k < cluster.size(); ++k) {
            const int cIdx = cluster[k];
            oobDelta += localGrid.calcOutOfBoundsPenalty(state.nodes[cIdx]) -
                        localGrid.calcOutOfBoundsPenalty(oldClusterNodes[k]);
        }
        nextOOB = state.curOOB + oobDelta;
    } else {
        nextOOB = localGrid.calcOutOfBoundsPenalty(state.nodes, ioLineConfig);
    }

    const int nextWireLen = config.useSimplifiedWireLength
        ? calcSimplifiedWireLengthMapped(state.nodes, state.mappedNetIndices, state.mappedNetTransports)
        : calcWireLengthMapped(state.nodes, state.mappedNetIndices, state.mappedNetTransports, &state.portCache);

    if (config.portExitGuardMode != PortExitGuardMode::Off && sameGridAsState &&
        nextOverlap == 0 && nextOOB == 0) {
        if (OptimizerGeometry::placementExitGuardRejects(
                state.nodes, state.nets, cluster.data(), oldClusterNodes.data(),
                static_cast<int>(cluster.size()), localGrid.width, localGrid.height,
                config.enableDynamicPorts, /*skipBothEndpointsChanged=*/true)) {
            portExitGuardRejections_.fetch_add(1, std::memory_order_relaxed);
            restoreClusterNodes();
            return false;
        }
    }

    const int nextPower = calcPowerPenaltyFast(state.nodes);
    const int nextIOLine = calcIOLinePenalty(state.nodes, state.nets, localGrid.width, localGrid.height);

    const int64_t baseNextEnergy =
        static_cast<int64_t>(config.alpha) * nextWireLen +
        static_cast<int64_t>(config.beta) * nextOverlap +
        static_cast<int64_t>(config.gamma) * nextOOB +
        static_cast<int64_t>(config.theta) * nextPower +
        static_cast<int64_t>(config.iota) * nextIOLine;

    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    const float acceptRoll = prob(localRng);

    int64_t maxRoutingBudget = std::numeric_limits<int64_t>::max();
    if (!passesMetropolisPreFilter(state.energy, baseNextEnergy, T, acceptRoll, maxRoutingBudget)) {
        restoreClusterNodes();
        return false;
    }

    int nextUnrouted = 0;
    int nextBends = 0;
    std::vector<RoutedNet> fallbackRoutes;

    if (useIncRouter) {
        const bool allowFallback = (nextOverlap == 0 && nextOOB == 0);
        const auto incRes = state.incRouter.evaluateMove(
            state.nodes, state.nets, cluster.data(), oldClusterNodes.data(),
            static_cast<int>(cluster.size()), allowFallback, state.routerWorkspace,
            maxRoutingBudget, config.epsilon, config.zeta,
            /*allowOnlineAStarCap=*/!allowFallback);
        nextUnrouted = incRes.unrouted;
        nextBends = incRes.bends;
    } else if (config.epsilon > 0 && !state.nets.empty()) {
        if (routeCacheOverride != nullptr) {
            for (int cIdx : cluster) {
                for (int netIdx : state.nodeIdxToNets[cIdx]) {
                    routeCacheOverride->invalidateNet(netIdx);
                }
            }
            fallbackRoutes = Router::routeAll(state.nodes, state.nets, localGrid.width, localGrid.height,
                                              routerOpts, routeCacheOverride, &state.routerWorkspace);
        } else {
            fallbackRoutes = evaluateRoutesIncremental(state.nodes, state.nets, localGrid.width, localGrid.height,
                                                       cluster, state.nodeIdxToNets, &state.routerWorkspace);
        }
        computeRouteMetrics(fallbackRoutes, static_cast<int>(state.nets.size()), nextUnrouted, nextBends);
    }

    const int64_t nextEnergy = baseNextEnergy +
                               static_cast<int64_t>(config.epsilon) * nextUnrouted +
                               static_cast<int64_t>(config.zeta) * nextBends;
    const int64_t deltaE = nextEnergy - state.energy;

    if (deltaE <= 0 || acceptRoll < std::exp(-deltaE / (T * PENALTY_SCALE))) {
        if (useIncRouter) {
            state.incRouter.commitPendingMove();
            if (syncRoutingOut) {
                state.routing = state.incRouter.routes();
            }
        } else if (!state.nets.empty()) {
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
        state.gridW = localGrid.width;
        state.gridH = localGrid.height;
        return true;
    }

    restoreClusterNodes();
    if (useIncRouter) {
        state.incRouter.rollbackPendingMove(state.nodes, state.nets);
    }
    return false;
}

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !grid) return;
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
            } else if (stWorkerState_.isValid()) {
                const std::vector<RoutedNet>* activeRoutes =
                    stWorkerState_.incRouter.isInitialized() ? &stWorkerState_.incRouter.routes() : nullptr;
                std::unique_lock<std::shared_mutex> lock(stateMutex_);
                recordParetoPointUnlocked(stWorkerState_, activeRoutes);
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
                               bool syncRoutingOut,
                               int portExitGuardRetry) {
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
    if (n == 0) return false;
    if (!state.topologyCacheValid) {
        rebuildThreadTopologyCache(state);
    }
    const auto& movable = movableIndices_;
    const bool isWolong = (ioLineConfig != nullptr && ioLineConfig->isWolong());
    const bool canDoDepotIOMove = config.enableDynamicPorts && !state.nets.empty() &&
        (depotOutputProviderIndices_.size() >= 2 || depotInputSinkIndices_.size() >= 2);
    const bool canDoBusClusterMove = hasGrid && isWolong && !depotBusPortIndices_.empty();

    if (movable.empty() && !canDoDepotIOMove) return false;

    // Ensure worker's incremental router is synchronized with current pre-move layout state.
    RouterOptions routerOpts;
    routerOpts.bendWeight = static_cast<float>(config.zeta);
    routerOpts.enableDynamicPorts = config.enableDynamicPorts;
    const bool useIncRouter = hasGrid && !state.nets.empty() && routeCacheOverride == nullptr && config.epsilon > 0;
    if (useIncRouter && !state.incRouter.matchesConfig(localGrid.width, localGrid.height,
                                                       state.nodes.size(), state.nets.size(),
                                                       routerOpts)) {
        if (state.routing.size() == state.nets.size() &&
            state.gridW == localGrid.width && state.gridH == localGrid.height) {
            state.incRouter.syncFromRoutes(state.nodes, state.nets, state.routing,
                                           localGrid.width, localGrid.height, routerOpts);
        } else {
            state.incRouter.rebuildFull(state.nodes, state.nets, localGrid.width, localGrid.height,
                                        routerOpts, state.routerWorkspace);
            state.routing = state.incRouter.routes();
        }
    }

    const bool canDoClusterMove = hasGrid && !movable.empty();
    if (canDoDepotIOMove || canDoBusClusterMove || canDoClusterMove) {
        std::uniform_int_distribution<int> specialRoll(0, 99);
        const int roll = specialRoll(localRng);
        if (canDoDepotIOMove && (movable.empty() || roll < 15)) {
            bool attempted = false;
            const bool accepted = tryDepotIOPoolMove(state, localGrid, hasGrid, T, localRng,
                                                     routeCacheOverride, syncRoutingOut, useIncRouter,
                                                     routerOpts, attempted);
            if (attempted || movable.empty()) {
                return accepted;
            }
        } else if (canDoBusClusterMove && roll >= 15 && roll < 21) {
            bool attempted = false;
            const bool accepted = tryWolongBusClusterMove(state, localGrid, hasGrid, T, localRng,
                                                          routeCacheOverride, syncRoutingOut, useIncRouter,
                                                          routerOpts, attempted);
            if (attempted) {
                return accepted;
            }
        } else if (canDoClusterMove && roll >= 21 && roll < 27) {
            bool attempted = false;
            const bool accepted = tryConnectedClusterMove(state, localGrid, hasGrid, T, localRng,
                                                          routeCacheOverride, syncRoutingOut, useIncRouter,
                                                          routerOpts, attempted);
            if (attempted) {
                return accepted;
            }
        }
    }

    if (movable.empty()) return false;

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
            // Swap positions of two random nodes (preserve IO orientation when swapping identical Loaders/Unloaders)
            if (idxA != idxB) {
                std::swap(state.nodes[idxA].x, state.nodes[idxB].x);
                std::swap(state.nodes[idxA].y, state.nodes[idxB].y);
                if (state.nodes[idxA].typeId == state.nodes[idxB].typeId &&
                    isLoaderOrUnloaderType(state.nodes[idxA].typeId)) {
                    std::swap(state.nodes[idxA].rotation, state.nodes[idxB].rotation);
                }
                state.nodes[idxA].invalidatePortCache();
                state.nodes[idxB].invalidatePortCache();
            } else return false;
            break;
        }
        case 1: {
            const std::vector<int>* incident =
                (idxA >= 0 && idxA < static_cast<int>(state.nodeIdxToNets.size()))
                    ? &state.nodeIdxToNets[idxA]
                    : nullptr;
            const bool hasIncidentNets = (incident == nullptr || !incident->empty());
            const bool useExitBias = config.enableExitAwareProposals && hasGrid && !state.nets.empty() &&
                hasIncidentNets &&
                !isLoaderOrUnloaderType(state.nodes[idxA].typeId) &&
                !isDepotBusSectionType(state.nodes[idxA].typeId) &&
                !isDepotBusPortType(state.nodes[idxA].typeId) &&
                !isExternalFluidExtractorType(state.nodes[idxA].typeId);
            if (useExitBias) {
                int bestRot = (oldNodeA.rotation + 90) % 360;
                bool bestFree = false;
                int bestExits = -1;
                int tiedCount = 0;
                for (int step = 1; step <= 3; ++step) {
                    const int rot = (oldNodeA.rotation + step * 90) % 360;
                    state.nodes[idxA].rotation = rot;
                    state.nodes[idxA].invalidatePortCache();
                    const bool free = (calcLocalOverlapForNode(state.nodes[idxA], idxA) == 0) &&
                                      (localGrid.calcOutOfBoundsPenalty(state.nodes[idxA]) == 0);
                    const int exits = OptimizerGeometry::countOpenPortExits(
                        state.nodes, state.nets, idxA, localGrid.width, localGrid.height,
                        config.enableDynamicPorts, incident);
                    const bool better = (free && !bestFree) || (free == bestFree && exits > bestExits);
                    if (better) {
                        bestFree = free;
                        bestExits = exits;
                        bestRot = rot;
                        tiedCount = 1;
                    } else if (free == bestFree && exits == bestExits) {
                        ++tiedCount;
                        std::uniform_int_distribution<int> tieDist(0, tiedCount - 1);
                        if (tieDist(localRng) == 0) bestRot = rot;
                    }
                }
                state.nodes[idxA].rotation = bestRot;
            } else {
                state.nodes[idxA].rotation = (state.nodes[idxA].rotation + 90) % 360;
            }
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
            } else if (ioLineConfig && ioLineConfig->isWolong() && isDepotBusPortType(state.nodes[idxA].typeId)) {
                std::uniform_int_distribution<int> snapRoll(0, 3);
                const auto portCandidates = (snapRoll(localRng) != 0)
                    ? OptimizerGeometry::collectWolongBusPortMoveCandidates(
                          state.nodes[idxA], state.nodes, localGrid.width, localGrid.height)
                    : std::vector<OptimizerGeometry::PoseCandidate>{};
                if (!portCandidates.empty()) {
                    std::uniform_int_distribution<int> portDist(0, static_cast<int>(portCandidates.size()) - 1);
                    const auto selected = portCandidates[portDist(localRng)];
                    state.nodes[idxA].x = selected.x;
                    state.nodes[idxA].y = selected.y;
                    state.nodes[idxA].rotation = selected.rotation;
                } else {
                    const int maxX = std::max(0, localGrid.width - state.nodes[idxA].getW());
                    const int maxY = std::max(0, localGrid.height - state.nodes[idxA].getH());
                    if (hasGrid && maxX >= 0 && maxY >= 0) {
                        std::uniform_int_distribution<int> inX(0, maxX);
                        std::uniform_int_distribution<int> inY(0, maxY);
                        state.nodes[idxA].x = inX(localRng);
                        state.nodes[idxA].y = inY(localRng);
                    } else {
                        state.nodes[idxA].x = xDist(localRng);
                        state.nodes[idxA].y = yDist(localRng);
                    }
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
                if (hasGrid && localGrid.width > 0 && localGrid.height > 0) {
                    const float tFrac = std::clamp(T / std::max(config.initialTemp, 0.001f), 0.0f, 1.0f);
                    const int span = std::max(localGrid.width, localGrid.height);
                    const int radius = std::max(2, static_cast<int>(std::ceil(std::sqrt(tFrac) * span * 0.5f)));
                    std::uniform_int_distribution<int> modeDist(0, 9);
                    auto sampleXY = [&]() -> std::pair<int, int> {
                        if (modeDist(localRng) == 0) {
                            return {xDist(localRng), yDist(localRng)};
                        }
                        std::uniform_int_distribution<int> moveDx(-radius, radius);
                        std::uniform_int_distribution<int> moveDy(-radius, radius);
                        return {
                            std::clamp(oldNodeA.x + moveDx(localRng), -2, localGrid.width + 4),
                            std::clamp(oldNodeA.y + moveDy(localRng), -2, localGrid.height + 4)
                        };
                    };
                    const std::vector<int>* incident =
                        (idxA >= 0 && idxA < static_cast<int>(state.nodeIdxToNets.size()))
                            ? &state.nodeIdxToNets[idxA]
                            : nullptr;
                    const bool hasIncidentNets = (incident == nullptr || !incident->empty());
                    if (config.enableExitAwareProposals && !state.nets.empty() && hasIncidentNets) {
                        int bestX = oldNodeA.x;
                        int bestY = oldNodeA.y;
                        bool bestFree = false;
                        int bestExits = -1;
                        for (int k = 0; k < 4; ++k) {
                            const auto [cx, cy] = sampleXY();
                            state.nodes[idxA].x = cx;
                            state.nodes[idxA].y = cy;
                            state.nodes[idxA].invalidatePortCache();
                            const bool free = (calcLocalOverlapForNode(state.nodes[idxA], idxA) == 0) &&
                                              (localGrid.calcOutOfBoundsPenalty(state.nodes[idxA]) == 0);
                            const int exits = OptimizerGeometry::countOpenPortExits(
                                state.nodes, state.nets, idxA, localGrid.width, localGrid.height,
                                config.enableDynamicPorts, incident);
                            if (k == 0 || (free && !bestFree) || (free == bestFree && exits > bestExits)) {
                                bestX = cx;
                                bestY = cy;
                                bestFree = free;
                                bestExits = exits;
                            }
                        }
                        state.nodes[idxA].x = bestX;
                        state.nodes[idxA].y = bestY;
                    } else {
                        const auto [cx, cy] = sampleXY();
                        state.nodes[idxA].x = cx;
                        state.nodes[idxA].y = cy;
                    }
                } else {
                    state.nodes[idxA].x = xDist(localRng);
                    state.nodes[idxA].y = yDist(localRng);
                }
            }
            state.nodes[idxA].invalidatePortCache();
            break;
        }
    }

    auto invalidatePortCacheForNodeIdx = [&](int nodeIdx) {
        invalidatePortCacheForThreadNode(state, config.useSimplifiedWireLength, nodeIdx);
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

    if (config.portExitGuardMode != PortExitGuardMode::Off && sameGridAsState &&
        nextOverlap == 0 && nextOOB == 0) {
        const int changedIndices[2] = {idxA, idxB};
        const FacilityNode oldPoses[2] = {oldNodeA, oldNodeB};
        const int changedCount = (action == 0 && idxA != idxB) ? 2 : 1;
        if (OptimizerGeometry::placementExitGuardRejects(
                state.nodes, state.nets, changedIndices, oldPoses, changedCount,
                localGrid.width, localGrid.height, config.enableDynamicPorts)) {
            for (int k = 0; k < changedCount; ++k) {
                state.nodes[changedIndices[k]] = oldPoses[k];
            }
            for (int k = 0; k < changedCount; ++k) {
                invalidatePortCacheForNodeIdx(changedIndices[k]);
                state.nodes[changedIndices[k]].invalidatePortCache();
            }
            portExitGuardRejections_.fetch_add(1, std::memory_order_relaxed);
            if (config.portExitGuardMode == PortExitGuardMode::Retry && portExitGuardRetry < 2) {
                portExitGuardRetriesUsed_.fetch_add(1, std::memory_order_relaxed);
                return perturbLocal(state, T, localRng, routeCacheOverride, syncRoutingOut,
                                    portExitGuardRetry + 1);
            }
            return false;
        }
    }

    int nextWireLen = 0;
    if (config.useSimplifiedWireLength &&
        static_cast<int>(state.nodeIdxToNets.size()) == n &&
        state.mappedNetTransports.size() == state.mappedNetIndices.size()) {
        auto manhattan = [](const FacilityNode& a, const FacilityNode& b) noexcept -> int {
            return std::abs(a.x - b.x) + std::abs(a.y - b.y);
        };
        int wireDelta = 0;
        const bool isSwap = (action == 0 && idxA != idxB);
        for (int netIdx : state.nodeIdxToNets[idxA]) {
            if (state.mappedNetTransports[netIdx] == TransportKind::UndergroundConduit) continue;
            const auto [sIdx, dIdx] = state.mappedNetIndices[netIdx];
            if (sIdx < 0 || dIdx < 0) continue;
            if (isSwap && ((sIdx == idxA && dIdx == idxB) || (sIdx == idxB && dIdx == idxA))) {
                continue; // Swapping both endpoints preserves |xA-xB| + |yA-yB|.
            }
            const int peerIdx = (sIdx == idxA) ? dIdx : sIdx;
            const auto& peer = state.nodes[peerIdx];
            wireDelta += manhattan(state.nodes[idxA], peer) - manhattan(oldNodeA, peer);
        }
        if (isSwap) {
            for (int netIdx : state.nodeIdxToNets[idxB]) {
                if (state.mappedNetTransports[netIdx] == TransportKind::UndergroundConduit) continue;
                const auto [sIdx, dIdx] = state.mappedNetIndices[netIdx];
                if (sIdx < 0 || dIdx < 0) continue;
                if ((sIdx == idxA && dIdx == idxB) || (sIdx == idxB && dIdx == idxA)) continue;
                const int peerIdx = (sIdx == idxB) ? dIdx : sIdx;
                const auto& peer = state.nodes[peerIdx];
                wireDelta += manhattan(state.nodes[idxB], peer) - manhattan(oldNodeB, peer);
            }
        }
        nextWireLen = state.curWireLen + wireDelta;
    } else {
        // Use thread-local portCache and thread-local net maps to avoid data races in MT mode
        nextWireLen = config.useSimplifiedWireLength
            ? calcSimplifiedWireLengthMapped(state.nodes, state.mappedNetIndices, state.mappedNetTransports)
            : calcWireLengthMapped(state.nodes, state.mappedNetIndices, state.mappedNetTransports, &state.portCache);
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
            nextIOLine = calcIOLinePenalty(state.nodes, state.nets, localGrid.width, localGrid.height);
        }
    } else {
        nextIOLine = calcIOLinePenalty(state.nodes, state.nets, localGrid.width, localGrid.height);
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
    if (!passesMetropolisPreFilter(state.energy, baseNextEnergy, T, acceptRoll, maxRoutingBudget)) {
        state.nodes[idxA] = oldNodeA;
        if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
        invalidatePortCacheForNodeIdx(idxA);
        if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);
        return false;
    }

    int nextUnrouted = 0;
    int nextBends = 0;
    std::vector<RoutedNet> fallbackRoutes;

    if (useIncRouter) {
        const int changedIndices[2] = {idxA, idxB};
        const FacilityNode oldNodes[2] = {oldNodeA, oldNodeB};
        const int changedCount = (action == 0 && idxA != idxB) ? 2 : 1;
        const bool allowFallback = (nextOverlap == 0 && nextOOB == 0);
        const auto incRes = state.incRouter.evaluateMove(state.nodes, state.nets,
                                                         changedIndices, oldNodes, changedCount,
                                                         allowFallback, state.routerWorkspace,
                                                         maxRoutingBudget,
                                                         config.epsilon, config.zeta,
                                                         /*allowOnlineAStarCap=*/!allowFallback);
        nextUnrouted = incRes.unrouted;
        nextBends = incRes.bends;
    } else if (config.epsilon > 0 && hasGrid && !state.nets.empty()) {
        std::vector<int> changedNodeIndices;
        changedNodeIndices.push_back(idxA);
        if (action == 0 && idxA != idxB) changedNodeIndices.push_back(idxB);

        if (routeCacheOverride != nullptr) {
            for (int nodeIdx : changedNodeIndices) {
                if (nodeIdx >= 0 && nodeIdx < static_cast<int>(state.nodeIdxToNets.size())) {
                    for (int netIdx : state.nodeIdxToNets[nodeIdx]) {
                        routeCacheOverride->invalidateNet(netIdx);
                    }
                }
            }
            fallbackRoutes = Router::routeAll(state.nodes, state.nets, localGrid.width, localGrid.height,
                                              routerOpts, routeCacheOverride, &state.routerWorkspace);
        } else {
            fallbackRoutes = evaluateRoutesIncremental(state.nodes, state.nets, localGrid.width, localGrid.height,
                                                       changedNodeIndices, state.nodeIdxToNets, &state.routerWorkspace);
        }
        computeRouteMetrics(fallbackRoutes, static_cast<int>(state.nets.size()), nextUnrouted, nextBends);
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
        } else if (hasGrid && !state.nets.empty()) {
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
            state.incRouter.rollbackPendingMove(state.nodes, state.nets);
        }
        invalidatePortCacheForNodeIdx(idxA);
        if (action == 0 && idxA != idxB) invalidatePortCacheForNodeIdx(idxB);
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | REJECTED | T: " << T);
    }
    return accepted;
}
