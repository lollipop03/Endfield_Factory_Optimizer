/** @file Router.cpp - Dual-layer A* pathfinding for orthogonal conveyor belts and overhead water pipes. */
#include "optimizer/Router.h"
#include "optimizer/RouterInternal.h"
#include "core/Debug.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <unordered_set>

using namespace RouterDetail;

namespace {

bool isCachedPathSafe(const std::vector<CellState>& gridMap,
                      int maxW, int maxH,
                      const FacilityNode& src,
                      const FacilityNode& dst,
                      const Port& bestSrc,
                      const Port& bestDst,
                      TransportKind netKind,
                      const std::vector<Port>& path) noexcept {
    if (path.size() < 2 || !(path.front() == bestSrc) || !(path.back() == bestDst)) {
        return false;
    }
    if (path.size() == 2) {
        return portsDirectlyAttached(src, bestSrc, dst, bestDst);
    }
    for (size_t pathIdx = 1; pathIdx + 1 < path.size(); ++pathIdx) {
        const auto& point = path[pathIdx];
        const auto& prev = path[pathIdx - 1];
        const auto& next = path[pathIdx + 1];
        const int inAxis = (point.x != prev.x) ? 0 : 1;
        const int outAxis = (next.x != point.x) ? 0 : 1;
        if (point.x < 0 || point.x >= maxW || point.y < 0 || point.y >= maxH) {
            return false;
        }
        const auto& cell = gridMap[point.y * maxW + point.x];
        if (cell.hasBuilding(netKind) || cell.hasTurn(netKind)) {
            return false;
        }
        if (inAxis != outAxis && (cell.hasHorz(netKind) || cell.hasVert(netKind))) {
            return false;
        }
        if ((inAxis == 0 && cell.hasHorz(netKind)) || (inAxis == 1 && cell.hasVert(netKind))) {
            return false;
        }
    }
    return true;
}

} // namespace

std::vector<RoutedNet> Router::routeAll(const std::vector<FacilityNode>& nodes,
                                        const std::vector<LogicNet>& nets,
                                        int gridW, int gridH,
                                        float bendWeight,
                                        bool enableDynamicPorts,
                                        RouteCache* cache,
                                        RouterWorkspace* workspace) {
    RouterOptions opts;
    opts.bendWeight = bendWeight;
    opts.enableDynamicPorts = enableDynamicPorts;
    return routeAll(nodes, nets, gridW, gridH, opts, cache, workspace);
}

std::vector<RoutedNet> Router::routeAll(const std::vector<FacilityNode>& nodes,
                                        const std::vector<LogicNet>& nets,
                                        int gridW, int gridH,
                                        const RouterOptions& options,
                                        RouteCache* cache,
                                        RouterWorkspace* workspace) {
    const float bendWeight = options.bendWeight;
    const bool enableDynamicPorts = options.enableDynamicPorts;
    DEBUG_LOG("ROUTER", "Starting routing for " << nets.size() << " nets on " << gridW << "x" << gridH << " grid");

    std::vector<RoutedNet> results(nets.size());
    for (size_t i = 0; i < nets.size(); i++) {
        results[i].netIdx = static_cast<int>(i);
        results[i].success = false;
        results[i].transport = nets[i].transport;
    }
    if (gridW <= 0 || gridH <= 0 || nets.empty()) {
        if (workspace) workspace->lastExpandedNodes = 0;
        return results;
    }

    RouterWorkspace localWorkspace;
    RouterWorkspace& ws = (workspace != nullptr) ? *workspace : localWorkspace;
    ws.ensureCapacity(gridW, gridH);
    ws.lastExpandedNodes = 0;

    const int maxW = gridW;
    const int maxH = gridH;
    const size_t cellCount = static_cast<size_t>(maxW) * static_cast<size_t>(maxH);
    const int bendWeightFixed = static_cast<int>(std::lround(bendWeight * 100.0f));

    auto cellIdx = [maxW](int x, int y) noexcept { return y * maxW + x; };
    auto stateIdx = [maxW](int x, int y, int dir) noexcept { return ((y * maxW + x) << 2) | dir; };

    auto& gridMap = ws.gridMap;
    std::fill_n(gridMap.data(), cellCount, CellState{});

    // Dense ID-to-index lookup (avoids per-call hash map allocation for typical node IDs).
    int maxDenseId = -1;
    bool hasFallbackIds = false;
    for (const auto& n : nodes) {
        if (n.id >= 0 && n.id < kDenseIdLimit) {
            if (n.id > maxDenseId) maxDenseId = n.id;
        } else {
            hasFallbackIds = true;
        }
    }
    if (maxDenseId >= 0) {
        ws.idToNodeIdx.assign(static_cast<size_t>(maxDenseId) + 1, -1);
    } else {
        ws.idToNodeIdx.clear();
    }
    std::unordered_map<int, int> fallbackIdToIdx;
    if (hasFallbackIds) fallbackIdToIdx.reserve(nodes.size());

    for (size_t idx = 0; idx < nodes.size(); ++idx) {
        const auto& n = nodes[idx];
        if (n.id >= 0 && n.id < kDenseIdLimit) {
            ws.idToNodeIdx[n.id] = static_cast<int>(idx);
        } else {
            fallbackIdToIdx[n.id] = static_cast<int>(idx);
        }
        const bool blocksBelt = !isBeltBridgeType(n.typeId);
        const bool blocksPipe = !isPipeBridgeType(n.typeId);
        if (blocksBelt || blocksPipe) {
            const int y0 = std::max(0, n.y);
            const int y1 = std::min(maxH, n.y + n.getH());
            const int x0 = std::max(0, n.x);
            const int x1 = std::min(maxW, n.x + n.getW());
            for (int y = y0; y < y1; y++) {
                const int rowBase = y * maxW;
                for (int x = x0; x < x1; x++) {
                    auto& cell = gridMap[rowBase + x];
                    if (blocksBelt) cell.setBeltBuilding();
                    if (blocksPipe) cell.setPipeBuilding();
                }
            }
        }
    }

    auto findNodeIdx = [&](int nodeId) noexcept -> int {
        if (nodeId >= 0 && nodeId < static_cast<int>(ws.idToNodeIdx.size())) {
            return ws.idToNodeIdx[nodeId];
        }
        if (hasFallbackIds) {
            auto it = fallbackIdToIdx.find(nodeId);
            if (it != fallbackIdToIdx.end()) return it->second;
        }
        return -1;
    };

    auto& netOrder = ws.netOrder;
    netOrder.resize(nets.size());
    std::iota(netOrder.begin(), netOrder.end(), 0);

    auto calcNetCenterDist = [&](int idx) noexcept -> float {
        const int sIdx = findNodeIdx(nets[idx].srcId);
        const int dIdx = findNodeIdx(nets[idx].dstId);
        if (sIdx < 0 || dIdx < 0) return 0.0f;
        return std::abs(nodes[sIdx].centerX() - nodes[dIdx].centerX()) +
               std::abs(nodes[sIdx].centerY() - nodes[dIdx].centerY());
    };

    if (options.netOrderingMode == NetOrderingMode::ConstrainedFirst) {
        std::vector<int> availPortScore(nets.size(), 0);
        for (size_t i = 0; i < nets.size(); ++i) {
            const int sIdx = findNodeIdx(nets[i].srcId);
            const int dIdx = findNodeIdx(nets[i].dstId);
            if (sIdx < 0 || dIdx < 0) continue;
            int sCount = 0, dCount = 0;
            if (!enableDynamicPorts && nets[i].srcPortIdx != -1) {
                sCount = 1;
            } else {
                for (const auto& po : nodes[sIdx].getWorldOutputs()) {
                    if (po.kind == nets[i].transport) ++sCount;
                }
            }
            if (!enableDynamicPorts && nets[i].dstPortIdx != -1) {
                dCount = 1;
            } else {
                for (const auto& pi : nodes[dIdx].getWorldInputs()) {
                    if (pi.kind == nets[i].transport) ++dCount;
                }
            }
            availPortScore[i] = sCount + dCount;
        }
        std::sort(netOrder.begin(), netOrder.end(), [&](int a, int b) {
            if (availPortScore[a] != availPortScore[b]) return availPortScore[a] < availPortScore[b];
            const float distA = calcNetCenterDist(a);
            const float distB = calcNetCenterDist(b);
            if (distA == distB) return a < b;
            return distA < distB;
        });
    } else {
        std::sort(netOrder.begin(), netOrder.end(), [&](int a, int b) {
            const float distA = calcNetCenterDist(a);
            const float distB = calcNetCenterDist(b);
            if (distA == distB) return a < b;
            return distA < distB; // Shortest manhattan distance first, deterministic tie-break
        });
    }

    std::unordered_map<std::pair<int, int>, std::string, PairHash> srcPortItem;
    std::unordered_map<std::pair<int, int>, std::string, PairHash> dstPortItem;
    srcPortItem.reserve(nets.size());
    dstPortItem.reserve(nets.size());

    for (const auto& n : nets) {
        if (n.srcPortIdx != -1) srcPortItem[{n.srcId, n.srcPortIdx}] = n.itemId;
        if (n.dstPortIdx != -1) dstPortItem[{n.dstId, n.dstPortIdx}] = n.itemId;
    }

    std::unordered_set<PortUseKey, PortUseKeyHash> usedPortsOverflow;

    auto isPortUsed = [&](int nodeIdx, int nodeId, int portIdx, bool isOutput) -> bool {
        if (portIdx >= 0 && portIdx < static_cast<int>(RouterWorkspace::kMaxPortMaskBits)) {
            const uint32_t mask = isOutput ? ws.usedOutMask[nodeIdx] : ws.usedInMask[nodeIdx];
            return (mask & (1u << portIdx)) != 0u;
        }
        return usedPortsOverflow.count(PortUseKey{nodeId, portIdx, isOutput}) != 0;
    };
    auto markPortUsed = [&](int nodeIdx, int nodeId, int portIdx, bool isOutput) {
        if (portIdx >= 0 && portIdx < static_cast<int>(RouterWorkspace::kMaxPortMaskBits)) {
            if (isOutput) ws.usedOutMask[nodeIdx] |= (1u << portIdx);
            else ws.usedInMask[nodeIdx] |= (1u << portIdx);
        } else {
            usedPortsOverflow.insert(PortUseKey{nodeId, portIdx, isOutput});
        }
    };

    struct PortCandidate {
        Port src;
        Port dst;
        int srcIdx;
        int dstIdx;
        float score;
    };
    std::vector<PortCandidate> candidates;
    std::vector<ActivePort> validSrcs;
    std::vector<ActivePort> validDsts;
    std::vector<ActivePort> routableSrcs;
    std::vector<ActivePort> routableDsts;

    const int maxPasses = (options.netOrderingMode == NetOrderingMode::AdaptiveFailFirst)
        ? (1 + std::max(0, options.maxFailFirstRetries))
        : 1;
    std::vector<CellState> buildingOnlyGrid;
    if (maxPasses > 1) {
        buildingOnlyGrid.assign(gridMap.begin(), gridMap.begin() + static_cast<ptrdiff_t>(cellCount));
    }

    std::vector<RoutedNet> bestResults;
    int bestFailed = static_cast<int>(nets.size()) + 1;
    int bestBends = std::numeric_limits<int>::max();

    for (int pass = 0; pass < maxPasses; ++pass) {
        if (pass > 0) {
            std::copy(buildingOnlyGrid.begin(), buildingOnlyGrid.end(), gridMap.begin());
            for (size_t i = 0; i < nets.size(); ++i) {
                results[i] = RoutedNet{};
                results[i].netIdx = static_cast<int>(i);
                results[i].success = false;
                results[i].transport = nets[i].transport;
            }
        }
        ws.usedOutMask.assign(nodes.size(), 0u);
        ws.usedInMask.assign(nodes.size(), 0u);
        usedPortsOverflow.clear();

    for (int netIdx : netOrder) {
        const auto& net = nets[netIdx];
        const TransportKind netKind = net.transport;
        const int srcNodeIdx = findNodeIdx(net.srcId);
        const int dstNodeIdx = findNodeIdx(net.dstId);
        if (srcNodeIdx < 0 || dstNodeIdx < 0) {
            results[netIdx].failReason = RouteFailReason::PortsInvalid;
            continue;
        }
        const FacilityNode* src = &nodes[srcNodeIdx];
        const FacilityNode* dst = &nodes[dstNodeIdx];

        const auto& srcOuts = src->getWorldOutputs();
        const auto& dstIns = dst->getWorldInputs();

        auto& currentRoute = results[netIdx];
        currentRoute.success = false;
        currentRoute.transport = netKind;
        currentRoute.failReason = RouteFailReason::None;

        if (netKind == TransportKind::UndergroundConduit) {
            evaluateUndergroundConduitNet(nets, netIdx, *src, *dst, currentRoute);
            if (!currentRoute.success) currentRoute.failReason = RouteFailReason::Unknown;
            continue;
        }

        const bool ignoreSrcItemLock = enableDynamicPorts && isDepotOutputProviderType(src->typeId);
        const bool ignoreDstItemLock = enableDynamicPorts && isDepotInputSinkType(dst->typeId);

        if (options.portSearchMode == PortSearchMode::MultiSourceTarget) {
            validSrcs.clear();
            validDsts.clear();
            for (size_t i = 0; i < srcOuts.size(); ++i) {
                const auto& po = srcOuts[i];
                if (po.kind != netKind) continue;
                if (!enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
                if (!ignoreSrcItemLock) {
                    auto itSrc = srcPortItem.find({net.srcId, (int)i});
                    if (itSrc != srcPortItem.end() && itSrc->second != net.itemId) continue;
                }
                if (isPortUsed(srcNodeIdx, net.srcId, (int)i, true)) continue;
                if (!isSourcePortInBounds(*src, po, maxW, maxH)) continue;
                validSrcs.push_back({po, (int)i, po.x + po.dx, po.y + po.dy,
                                     dirFromDelta(po.dx, po.dy), net.srcPortIdx == (int)i});
            }
            for (size_t j = 0; j < dstIns.size(); ++j) {
                const auto& pi = dstIns[j];
                if (pi.kind != netKind) continue;
                if (!enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
                if (!ignoreDstItemLock) {
                    auto itDst = dstPortItem.find({net.dstId, (int)j});
                    if (itDst != dstPortItem.end() && itDst->second != net.itemId) continue;
                }
                if (isPortUsed(dstNodeIdx, net.dstId, (int)j, false)) continue;
                if (pi.x < 0 || pi.y < 0 || pi.x >= maxW || pi.y >= maxH) continue;
                validDsts.push_back({pi, (int)j, pi.x + pi.dx, pi.y + pi.dy,
                                     dirFromDelta(-pi.dx, -pi.dy), net.dstPortIdx == (int)j});
            }
            if (validSrcs.empty() || validDsts.empty()) {
                currentRoute.failReason = RouteFailReason::PortsInvalid;
                continue;
            }

            // Preferred ports first for deterministic tie-breaking.
            std::stable_partition(validSrcs.begin(), validSrcs.end(), [](const ActivePort& p) { return p.preferred; });
            std::stable_partition(validDsts.begin(), validDsts.end(), [](const ActivePort& p) { return p.preferred; });

            currentRoute.srcPortIdx = validSrcs.front().portIdx;
            currentRoute.dstPortIdx = validDsts.front().portIdx;

            // Check direct IO attachment first.
            int directSrcPos = -1, directDstPos = -1;
            if (tryDirectAttachment(validSrcs, validDsts, *src, *dst, directSrcPos, directDstPos)) {
                const auto& ds = validSrcs[directSrcPos];
                const auto& dd = validDsts[directDstPos];
                currentRoute.success = true;
                currentRoute.srcPortIdx = ds.portIdx;
                currentRoute.dstPortIdx = dd.portIdx;
                currentRoute.path = {ds.port, dd.port};
                currentRoute.length = 2;
                currentRoute.bends = 0;
                currentRoute.intersections = 0;
                markPortUsed(srcNodeIdx, net.srcId, ds.portIdx, true);
                markPortUsed(dstNodeIdx, net.dstId, dd.portIdx, false);
                if (cache != nullptr) {
                    const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                            dst->x, dst->y, dst->rotation,
                                            ds.portIdx, dd.portIdx, maxW, maxH,
                                            static_cast<uint8_t>(netKind), bendWeightFixed};
                    cache->put(key, currentRoute);
                }
                continue;
            }

            // Optional RouteCache check for the preferred / primary port pair.
            if (cache != nullptr) {
                const auto& ps = validSrcs.front();
                const auto& pd = validDsts.front();
                const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                        dst->x, dst->y, dst->rotation,
                                        ps.portIdx, pd.portIdx, maxW, maxH,
                                        static_cast<uint8_t>(netKind), bendWeightFixed};
                auto cachedResult = cache->get(key);
                if (cachedResult.has_value() && cachedResult.value().success &&
                    isCachedPathSafe(gridMap, maxW, maxH, *src, *dst, ps.port, pd.port,
                                     netKind, cachedResult.value().path)) {
                    currentRoute = cachedResult.value();
                    currentRoute.netIdx = netIdx;
                    currentRoute.srcPortIdx = ps.portIdx;
                    currentRoute.dstPortIdx = pd.portIdx;
                    currentRoute.transport = netKind;
                    currentRoute.intersections = commitPathToGrid(gridMap, maxW, currentRoute.path, netKind);
                    markPortUsed(srcNodeIdx, net.srcId, ps.portIdx, true);
                    markPortUsed(dstNodeIdx, net.dstId, pd.portIdx, false);
                    continue;
                }
            }

            // Filter to ports whose exit/entry cells are open on the current grid.
            routableSrcs.clear();
            bool srcHasBuildingFreeExit = false;
            for (const auto& s : validSrcs) {
                if (s.exitX < 0 || s.exitY < 0 || s.exitX >= maxW || s.exitY >= maxH) continue;
                const auto& cell = gridMap[cellIdx(s.exitX, s.exitY)];
                if (cell.hasBuilding(netKind)) continue;
                srcHasBuildingFreeExit = true;
                if (cell.hasTurn(netKind) || hasSameAxisLine(cell, netKind, s.dir)) continue;
                routableSrcs.push_back(s);
            }
            routableDsts.clear();
            bool dstHasBuildingFreeExit = false;
            for (const auto& d : validDsts) {
                if (d.exitX < 0 || d.exitY < 0 || d.exitX >= maxW || d.exitY >= maxH) continue;
                const auto& cell = gridMap[cellIdx(d.exitX, d.exitY)];
                if (cell.hasBuilding(netKind)) continue;
                dstHasBuildingFreeExit = true;
                if (cell.hasTurn(netKind) || hasSameAxisLine(cell, netKind, d.dir)) continue;
                routableDsts.push_back(d);
            }

            if (routableSrcs.empty() || routableDsts.empty()) {
                currentRoute.failReason = (srcHasBuildingFreeExit && dstHasBuildingFreeExit)
                    ? RouteFailReason::ExitsBlocked : RouteFailReason::ExitsBlockedByPlacement;
                continue;
            }
            if (runMultiSourceTargetAStar(ws, gridMap, maxW, maxH, netKind, bendWeight,
                                          routableSrcs, routableDsts, currentRoute)) {
                currentRoute.intersections = commitPathToGrid(gridMap, maxW, currentRoute.path, netKind);
                markPortUsed(srcNodeIdx, net.srcId, currentRoute.srcPortIdx, true);
                markPortUsed(dstNodeIdx, net.dstId, currentRoute.dstPortIdx, false);
                if (cache != nullptr) {
                    const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                            dst->x, dst->y, dst->rotation,
                                            currentRoute.srcPortIdx, currentRoute.dstPortIdx, maxW, maxH,
                                            static_cast<uint8_t>(netKind), bendWeightFixed};
                    cache->put(key, currentRoute);
                }
            } else {
                currentRoute.failReason = RouteFailReason::MidGridBlocked;
            }
            continue;
        }

        // PairwiseBounded / PairwiseAdaptiveExpand modes
        candidates.clear();
        candidates.reserve(srcOuts.size() * dstIns.size());

        for (size_t i = 0; i < srcOuts.size(); i++) {
            const auto& po = srcOuts[i];
            if (po.kind != netKind) continue;
            if (!enableDynamicPorts && net.srcPortIdx != -1 && net.srcPortIdx != (int)i) continue;
            if (!ignoreSrcItemLock) {
                auto itSrc = srcPortItem.find({net.srcId, (int)i});
                if (itSrc != srcPortItem.end() && itSrc->second != net.itemId) continue;
            }
            if (isPortUsed(srcNodeIdx, net.srcId, (int)i, true)) continue;

            for (size_t j = 0; j < dstIns.size(); j++) {
                const auto& pi = dstIns[j];
                if (pi.kind != netKind) continue;
                if (!enableDynamicPorts && net.dstPortIdx != -1 && net.dstPortIdx != (int)j) continue;
                if (!ignoreDstItemLock) {
                    auto itDst = dstPortItem.find({net.dstId, (int)j});
                    if (itDst != dstPortItem.end() && itDst->second != net.itemId) continue;
                }
                if (isPortUsed(dstNodeIdx, net.dstId, (int)j, false)) continue;

                float score = static_cast<float>(std::abs(po.x - pi.x) + std::abs(po.y - pi.y));
                if (net.srcPortIdx == (int)i) score -= 0.1f;
                if (net.dstPortIdx == (int)j) score -= 0.1f;

                const int startX = po.x + po.dx;
                const int startY = po.y + po.dy;
                const int endX = pi.x + pi.dx;
                const int endY = pi.y + pi.dy;
                const bool endpointOutOfBounds =
                    startX < 0 || startY < 0 || startX >= maxW || startY >= maxH ||
                    endX < 0 || endY < 0 || endX >= maxW || endY >= maxH;
                if (endpointOutOfBounds) score += 1000.0f;

                candidates.push_back({po, pi, (int)i, (int)j, score});
            }
        }
        if (candidates.empty()) {
            currentRoute.failReason = RouteFailReason::PortsInvalid;
            continue;
        }

        std::sort(candidates.begin(), candidates.end(), [](const PortCandidate& a, const PortCandidate& b) {
            if (a.score == b.score) {
                if (a.srcIdx == b.srcIdx) return a.dstIdx < b.dstIdx;
                return a.srcIdx < b.srcIdx;
            }
            return a.score < b.score;
        });

        const size_t maxPortAttempts =
            (options.portSearchMode == PortSearchMode::PairwiseAdaptiveExpand)
                ? candidates.size()
                : std::min<size_t>(std::max<size_t>(1, options.maxPairwiseAttempts), candidates.size());
        bool routed = false;

        for (size_t attempt = 0; attempt < maxPortAttempts; ++attempt) {
            const auto& candidate = candidates[attempt];
            const Port bestSrc = candidate.src;
            const Port bestDst = candidate.dst;
            const int bestSrcIdx = candidate.srcIdx;
            const int bestDstIdx = candidate.dstIdx;

            currentRoute.srcPortIdx = bestSrcIdx;
            currentRoute.dstPortIdx = bestDstIdx;

            auto reserveSelectedPorts = [&]() {
                markPortUsed(srcNodeIdx, net.srcId, bestSrcIdx, true);
                markPortUsed(dstNodeIdx, net.dstId, bestDstIdx, false);
            };

            const RouteCacheKey key{netIdx, src->x, src->y, src->rotation,
                                    dst->x, dst->y, dst->rotation,
                                    bestSrcIdx, bestDstIdx, maxW, maxH,
                                    static_cast<uint8_t>(netKind), bendWeightFixed};

            if (cache != nullptr) {
                auto cachedResult = cache->get(key);
                if (cachedResult.has_value()) {
                    if (!cachedResult.value().success) {
                        continue;
                    }

                    bool pathSafe = true;
                    const auto& path = cachedResult.value().path;
                    if (path.size() < 2 || !(path.front() == bestSrc) || !(path.back() == bestDst)) {
                        pathSafe = false;
                    } else if (path.size() == 2 && !portsDirectlyAttached(*src, bestSrc, *dst, bestDst)) {
                        pathSafe = false;
                    }
                    for (size_t pathIdx = 1; pathSafe && pathIdx + 1 < path.size(); ++pathIdx) {
                        const auto& point = path[pathIdx];
                        const auto& prev = path[pathIdx - 1];
                        const auto& next = path[pathIdx + 1];
                        const int inAxis = (point.x != prev.x) ? 0 : 1;
                        const int outAxis = (next.x != point.x) ? 0 : 1;
                        if (point.x < 0 || point.x >= maxW || point.y < 0 || point.y >= maxH) {
                            pathSafe = false;
                            break;
                        }
                        const auto& cell = gridMap[cellIdx(point.x, point.y)];
                        if (cell.hasBuilding(netKind)) {
                            pathSafe = false;
                            break;
                        }
                        if (cell.hasTurn(netKind)) {
                            pathSafe = false;
                            break;
                        }
                        if (inAxis != outAxis && (cell.hasHorz(netKind) || cell.hasVert(netKind))) {
                            pathSafe = false;
                            break;
                        }
                        if ((inAxis == 0 && cell.hasHorz(netKind)) || (inAxis == 1 && cell.hasVert(netKind))) {
                            pathSafe = false;
                            break;
                        }
                    }

                    if (pathSafe) {
                        auto& rNet = results[netIdx];
                        rNet = cachedResult.value();
                        rNet.netIdx = netIdx;
                        rNet.srcPortIdx = bestSrcIdx;
                        rNet.dstPortIdx = bestDstIdx;
                        rNet.transport = netKind;
                        rNet.intersections = commitPathToGrid(gridMap, maxW, rNet.path, netKind);
                        reserveSelectedPorts();
                        routed = true;
                        break;
                    }
                }
            }

            if (!isSourcePortInBounds(*src, bestSrc, maxW, maxH) ||
                bestDst.x < 0 || bestDst.y < 0 || bestDst.x >= maxW || bestDst.y >= maxH) {
                continue;
            }

            auto commitDirectAttachmentRoute = [&](RoutedNet& routeOut) {
                routeOut.success = true;
                routeOut.transport = netKind;
                routeOut.path.clear();
                routeOut.path.push_back(bestSrc);
                routeOut.path.push_back(bestDst);
                routeOut.length = (int)routeOut.path.size();
                routeOut.bends = 0;
                routeOut.intersections = 0;
                reserveSelectedPorts();
            };

            int startX = bestSrc.x + bestSrc.dx;
            int startY = bestSrc.y + bestSrc.dy;
            int endX = bestDst.x + bestDst.dx;
            int endY = bestDst.y + bestDst.dy;

            if ((startX == bestDst.x && startY == bestDst.y) || (endX == bestSrc.x && endY == bestSrc.y)) {
                if (portsDirectlyAttached(*src, bestSrc, *dst, bestDst)) {
                    commitDirectAttachmentRoute(results[netIdx]);
                    if (cache != nullptr) cache->put(key, results[netIdx]);
                    routed = true;
                    break;
                }
                continue;
            }

            if (startX < 0 || startY < 0 || startX >= maxW || startY >= maxH) continue;
            if (endX < 0 || endY < 0 || endX >= maxW || endY >= maxH) continue;
            if (gridMap[cellIdx(startX, startY)].hasBuilding(netKind) ||
                gridMap[cellIdx(endX, endY)].hasBuilding(netKind)) continue;
            if (gridMap[cellIdx(startX, startY)].hasTurn(netKind) ||
                gridMap[cellIdx(endX, endY)].hasTurn(netKind)) continue;

            const int startDir = dirFromDelta(bestSrc.dx, bestSrc.dy);
            const int enterDstDir = dirFromDelta(-bestDst.dx, -bestDst.dy);
            if (hasSameAxisLine(gridMap[cellIdx(startX, startY)], netKind, startDir) ||
                hasSameAxisLine(gridMap[cellIdx(endX, endY)], netKind, enterDstDir)) {
                continue;
            }

            const uint32_t gen = ws.nextSearchGen();
            auto& openHeap = ws.openHeap;
            openHeap.clear();
            auto& visitGen = ws.visitGen;
            auto& costSoFar = ws.costSoFar;
            auto& parentState = ws.parentState;

            const int startState = stateIdx(startX, startY, startDir);
            const float startH = calcBendHeuristic(startX, startY, startDir, endX, endY, enterDstDir, bendWeight);
            visitGen[startState] = gen;
            costSoFar[startState] = 0.0f;
            parentState[startState] = -2; // Root sentinel
            openHeap.push_back({startX, startY, startDir, 0.0f, startH});

            const auto& endCell = gridMap[cellIdx(endX, endY)];
            const bool endCellAllowsTurn = !endCell.hasHorz(netKind) && !endCell.hasVert(netKind);

            bool found = false;
            int bestEndState = -1;
            float bestGoalCost = std::numeric_limits<float>::infinity();
            constexpr OpenNodeGreater heapCmp{};

            while (!openHeap.empty()) {
                std::pop_heap(openHeap.begin(), openHeap.end(), heapCmp);
                const AStarOpenNode current = openHeap.back();
                openHeap.pop_back();

                // Admissible lower bound: no remaining state can beat bestGoalCost.
                if (current.f >= bestGoalCost) {
                    break;
                }

                const int curState = stateIdx(current.x, current.y, current.dir);
                if (visitGen[curState] == gen && current.g > costSoFar[curState]) continue;
                ws.lastExpandedNodes++;

                if (current.x == endX && current.y == endY) {
                    if (current.dir == enterDstDir) {
                        if (current.g < bestGoalCost) {
                            bestGoalCost = current.g;
                            bestEndState = curState;
                            found = true;
                        }
                    } else if (current.dir != oppositeDir(enterDstDir) && endCellAllowsTurn) {
                        // Allow a clean 90-degree turn on empty (endX, endY) into bestDst.
                        const float turnGoalCost = current.g + bendWeight;
                        if (turnGoalCost < bestGoalCost) {
                            bestGoalCost = turnGoalCost;
                            bestEndState = curState;
                            found = true;
                        }
                    }
                    // Never expand out of the single target cell: any return would self-collide on endCell.
                    continue;
                }

                const auto& currentCell = gridMap[cellIdx(current.x, current.y)];
                const bool canTurnHere = !currentCell.hasHorz(netKind) && !currentCell.hasVert(netKind);

                for (int nextDir = 0; nextDir < 4; ++nextDir) {
                    if (nextDir == oppositeDir(current.dir)) continue; // No 180-degree U-turn

                    const int nx = current.x + kDirDx[nextDir];
                    const int ny = current.y + kDirDy[nextDir];
                    if (nx < 0 || nx >= maxW || ny < 0 || ny >= maxH) continue;

                    const bool isTurn = (nextDir != current.dir);
                    if (isTurn && !canTurnHere) continue;

                    const auto& nextCell = gridMap[cellIdx(nx, ny)];
                    if (nextCell.hasBuilding(netKind)) continue;
                    if (nextCell.hasTurn(netKind)) continue;
                    if (hasSameAxisLine(nextCell, netKind, nextDir)) continue;

                    const float addedCost = isTurn ? (1.0f + bendWeight) : 1.0f;
                    const float newCost = current.g + addedCost;
                    const int nextState = stateIdx(nx, ny, nextDir);
                    if (visitGen[nextState] != gen || newCost < costSoFar[nextState]) {
                        visitGen[nextState] = gen;
                        costSoFar[nextState] = newCost;
                        parentState[nextState] = curState;
                        const float h = calcBendHeuristic(nx, ny, nextDir, endX, endY, enterDstDir, bendWeight);
                        const float nextF = newCost + h;
                        if (nextF < bestGoalCost) {
                            openHeap.push_back({nx, ny, nextDir, newCost, nextF});
                            std::push_heap(openHeap.begin(), openHeap.end(), heapCmp);
                        }
                    }
                }
            }

            auto& rNet = results[netIdx];
            rNet.success = found;
            rNet.transport = netKind;
            if (!found) {
                continue;
            }

            std::vector<Port> path;
            int curr = bestEndState;

            path.push_back(bestDst);
            while (curr >= 0) {
                const int cell = curr >> 2;
                const int cx = cell % maxW;
                const int cy = cell / maxW;
                path.push_back({cx, cy, 0, 0, netKind});
                curr = parentState[curr];
            }
            path.push_back(bestSrc);
            std::reverse(path.begin(), path.end());
            rNet.path = path;
            rNet.length = (int)path.size();

            int bends = 0;
            if (path.size() >= 3) {
                for (size_t pathIdx = 1; pathIdx < path.size() - 1; pathIdx++) {
                    int px = path[pathIdx - 1].x;
                    int py = path[pathIdx - 1].y;
                    int cx = path[pathIdx].x;
                    int cy = path[pathIdx].y;
                    int nx = path[pathIdx + 1].x;
                    int ny = path[pathIdx + 1].y;
                    if ((cx - px) * (ny - cy) - (cy - py) * (nx - cx) != 0) {
                        bends++;
                    }
                }
            }
            rNet.bends = bends;

            DEBUG_LOG("ROUTER", "Net " << netIdx << " (" << transportKindToString(netKind) << ") SUCCESS | Src("
                      << bestSrc.x << "," << bestSrc.y << ") -> Dst(" << bestDst.x << "," << bestDst.y
                      << ") | Length: " << rNet.length << " | Bends: " << bends);

            rNet.intersections = commitPathToGrid(gridMap, maxW, path, netKind);
            if (cache != nullptr) {
                cache->put(key, rNet);
            }
            reserveSelectedPorts();
            routed = true;
            break;
        }

        if (!routed) {
            const auto& firstCandidate = candidates.front();
            currentRoute.srcPortIdx = firstCandidate.srcIdx;
            currentRoute.dstPortIdx = firstCandidate.dstIdx;
            currentRoute.failReason = RouteFailReason::MidGridBlocked;
            DEBUG_LOG("ROUTER", "Net " << netIdx << " (" << transportKindToString(netKind)
                      << ") FAILED | No path found after " << maxPortAttempts << " candidate port attempts");
        }
    }

        int passFailed = 0;
        int passBends = 0;
        for (const auto& r : results) {
            if (r.success) passBends += r.bends;
            else ++passFailed;
        }
        if (passFailed < bestFailed || (passFailed == bestFailed && passBends < bestBends)) {
            bestFailed = passFailed;
            bestBends = passBends;
            if (maxPasses > 1) {
                bestResults = results;
            }
        }
        if (passFailed == 0 || pass + 1 >= maxPasses) {
            break;
        }
        // Promote failed nets to front while preserving relative order for next retry pass.
        std::stable_partition(netOrder.begin(), netOrder.end(), [&](int idx) {
            return !results[idx].success;
        });
    } // end ordering pass loop

    if (maxPasses > 1 && !bestResults.empty()) {
        results = std::move(bestResults);
    }

#ifdef DEBUG_OUTPUT
    // Summary
    int successful = 0, failed = 0;
    for (const auto& r : results) {
        if (r.success) successful++;
        else failed++;
    }
    DEBUG_LOG("ROUTER", "Routing complete | Success: " << successful << " | Failed: " << failed
              << " | Total: " << nets.size());
#endif

    return results;
}
