/** @file CompactorSAMetrics.cpp - Energy component evaluators and route-cache helpers for CompactorSA. */
#include "optimizer/CompactorSA.h"
#include "optimizer/CompactorSAInternal.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/Router.h"
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

using CompactorSADetail::computeRouteMetrics;

namespace {
constexpr int kNoPortDistance = std::numeric_limits<int>::max();

void mapNetsToNodeIndices(const std::vector<FacilityNode>& nodes,
                          const std::vector<LogicNet>& activeNets,
                          std::vector<std::pair<int, int>>& outPairs,
                          std::vector<TransportKind>& outKinds) {
    outPairs.clear();
    outKinds.clear();
    if (nodes.empty() || activeNets.empty()) return;

    std::unordered_map<int, int> idToIdx;
    idToIdx.reserve(nodes.size() * 2 + 1);
    for (size_t i = 0; i < nodes.size(); ++i) {
        idToIdx[nodes[i].id] = static_cast<int>(i);
    }

    outPairs.reserve(activeNets.size());
    outKinds.reserve(activeNets.size());
    for (const auto& net : activeNets) {
        auto itS = idToIdx.find(net.srcId);
        auto itD = idToIdx.find(net.dstId);
        if (itS != idToIdx.end() && itD != idToIdx.end()) {
            outPairs.push_back({itS->second, itD->second});
            outKinds.push_back(net.transport);
        }
    }
}
} // namespace

int CompactorSA::calcWireLength() const {
    return calcWireLength(currentState.nodes, activeNetsFor(currentState));
}

int CompactorSA::calcWireLength(const std::vector<FacilityNode>& nodes, PortPairCache* cacheOverride) const {
    return calcWireLengthMapped(nodes, mappedNetIndices_, mappedNetTransports_, cacheOverride);
}

int CompactorSA::calcWireLength(const std::vector<FacilityNode>& nodes,
                                const std::vector<LogicNet>& activeNets,
                                PortPairCache* cacheOverride) const {
    std::vector<std::pair<int, int>> pairs;
    std::vector<TransportKind> kinds;
    mapNetsToNodeIndices(nodes, activeNets, pairs, kinds);
    return calcWireLengthMapped(nodes, pairs, kinds, cacheOverride);
}

int CompactorSA::calcWireLengthMapped(const std::vector<FacilityNode>& nodes,
                                      const std::vector<std::pair<int, int>>& netPairs,
                                      const std::vector<TransportKind>& netKinds,
                                      PortPairCache* cacheOverride) const {
    int total = 0;
    struct PortUseKey {
        int nodeId;
        int portIdx;
        bool isOutput;

        bool operator==(const PortUseKey& other) const noexcept {
            return nodeId == other.nodeId &&
                   portIdx == other.portIdx &&
                   isOutput == other.isOutput;
        }
    };

    struct PortUseKeyHash {
        std::size_t operator()(const PortUseKey& key) const noexcept {
            std::size_t h1 = std::hash<int>{}(key.nodeId);
            std::size_t h2 = std::hash<int>{}(key.portIdx);
            std::size_t h3 = std::hash<bool>{}(key.isOutput);
            return h1 ^ (h2 << 1) ^ (h3 << 2);
        }
    };

    std::unordered_set<PortUseKey, PortUseKeyHash> usedPorts;
    usedPorts.reserve(netPairs.size() * 2 + 1);
    
    // Use thread-local cache if provided, otherwise use shared cache
    PortPairCache* cache = cacheOverride ? cacheOverride : &portCache_;

    for (size_t netIdx = 0; netIdx < netPairs.size(); netIdx++) {
        const auto& netP = netPairs[netIdx];
        if (netP.first < 0 || netP.second < 0) continue;
        const TransportKind netKind = (netIdx < netKinds.size())
            ? netKinds[netIdx]
            : TransportKind::Conveyor;
        if (netKind == TransportKind::UndergroundConduit) continue;
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];

        const auto& aOuts = a.getWorldOutputs();
        const auto& bIns = b.getWorldInputs();

        int minDist = kNoPortDistance;
        int bestSrcIdx = -1, bestDstIdx = -1;
        auto isUsed = [&](int nodeId, int portIdx, bool isOutput) {
            return usedPorts.count(PortUseKey{nodeId, portIdx, isOutput}) != 0;
        };

        // Check cache first if both nodes haven't moved recently
        auto cacheIt = cache->bestPairs.find(netIdx);
        if (cacheIt != cache->bestPairs.end()) {
            int srcIdx = cacheIt->second.first;
            int dstIdx = cacheIt->second.second;

            // Validate cached indices are still valid and transport-compatible
            if (srcIdx >= 0 && srcIdx < (int)aOuts.size() &&
                dstIdx >= 0 && dstIdx < (int)bIns.size()) {
                const auto& po = aOuts[srcIdx];
                const auto& pi = bIns[dstIdx];

                if (po.kind == netKind && pi.kind == netKind &&
                    !isUsed(a.id, srcIdx, true) && !isUsed(b.id, dstIdx, false)) {
                    // Cache hit - use cached port pair
                    minDist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
                    bestSrcIdx = srcIdx;
                    bestDstIdx = dstIdx;
                }
            }
        }

        // Cache miss or invalidated - do expensive O(P²) port matching
        if (minDist == kNoPortDistance) {
            for (size_t srcIdx = 0; srcIdx < aOuts.size(); srcIdx++) {
                const auto& po = aOuts[srcIdx];
                if (po.kind != netKind) continue;
                if (isUsed(a.id, (int)srcIdx, true)) continue;

                for (size_t dstIdx = 0; dstIdx < bIns.size(); dstIdx++) {
                    const auto& pi = bIns[dstIdx];
                    if (pi.kind != netKind) continue;
                    if (isUsed(b.id, (int)dstIdx, false)) continue;

                    int dist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
                    if (dist < minDist) {
                        minDist = dist;
                        bestSrcIdx = srcIdx;
                        bestDstIdx = dstIdx;
                    }
                }
            }

            // Update cache with new best pair
            if (bestSrcIdx >= 0 && bestDstIdx >= 0) {
                cache->bestPairs[netIdx] = {bestSrcIdx, bestDstIdx};
            }
        }
        
        // Fallback to center distance if no ports exist or all are used
        if (minDist == kNoPortDistance) {
            minDist = std::abs(a.x - b.x) + std::abs(a.y - b.y);
        } else if (bestSrcIdx >= 0 && bestDstIdx >= 0) {
            usedPorts.insert(PortUseKey{a.id, bestSrcIdx, true});
            usedPorts.insert(PortUseKey{b.id, bestDstIdx, false});
        }
        total += minDist;
    }
    return total;
}

int CompactorSA::calcActiveWireLength(const std::vector<FacilityNode>& nodes,
                                      PortPairCache* cacheOverride,
                                      bool bypassPortCache) const {
    return calcActiveWireLength(nodes, activeNetsFor(currentState), cacheOverride, bypassPortCache);
}

int CompactorSA::calcActiveWireLength(const std::vector<FacilityNode>& nodes,
                                      const std::vector<LogicNet>& activeNets,
                                      PortPairCache* cacheOverride,
                                      bool bypassPortCache) const {
    if (config.useSimplifiedWireLength) {
        return calcSimplifiedWireLength(nodes, activeNets);
    }
    if (bypassPortCache) {
        PortPairCache scratch;
        return calcWireLength(nodes, activeNets, &scratch);
    }
    return calcWireLength(nodes, activeNets, cacheOverride);
}

int CompactorSA::calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes) const {
    return calcSimplifiedWireLengthMapped(nodes, mappedNetIndices_, mappedNetTransports_);
}

int CompactorSA::calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes,
                                          const std::vector<LogicNet>& activeNets) const {
    std::vector<std::pair<int, int>> pairs;
    std::vector<TransportKind> kinds;
    mapNetsToNodeIndices(nodes, activeNets, pairs, kinds);
    return calcSimplifiedWireLengthMapped(nodes, pairs, kinds);
}

int CompactorSA::calcSimplifiedWireLengthMapped(const std::vector<FacilityNode>& nodes,
                                                const std::vector<std::pair<int, int>>& netPairs,
                                                const std::vector<TransportKind>& netKinds) const {
    int total = 0;
    for (size_t netIdx = 0; netIdx < netPairs.size(); ++netIdx) {
        if (netIdx < netKinds.size() &&
            netKinds[netIdx] == TransportKind::UndergroundConduit) {
            continue;
        }
        const auto& netP = netPairs[netIdx];
        if (netP.first < 0 || netP.second < 0) continue;
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];
        total += std::abs(a.x - b.x) + std::abs(a.y - b.y);
    }
    return total;
}

int CompactorSA::calcOverlapArea() const {
    auto floorDiv = [](int value, int divisor) {
        if (value >= 0) return value / divisor;
        return -(((-value) + divisor - 1) / divisor);
    };

    constexpr int kCellSize = 8;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    std::unordered_map<uint64_t, std::vector<int>> buckets;
    buckets.reserve(currentState.nodes.size() * 2 + 1);

    for (int i = 0; i < (int)currentState.nodes.size(); ++i) {
        const auto& n = currentState.nodes[i];
        int x0 = floorDiv(n.x, kCellSize);
        int y0 = floorDiv(n.y, kCellSize);
        int x1 = floorDiv(n.x + n.getW(), kCellSize);
        int y1 = floorDiv(n.y + n.getH(), kCellSize);
        for (int by = y0; by <= y1; ++by) {
            for (int bx = x0; bx <= x1; ++bx) {
                buckets[key(bx, by)].push_back(i);
            }
        }
    }

    int total = 0;
    std::unordered_set<uint64_t> seenPairs;
    seenPairs.reserve(currentState.nodes.size() * 4 + 1);

    for (const auto& entry : buckets) {
        const auto& vec = entry.second;
        for (size_t i = 0; i < vec.size(); ++i) {
            for (size_t j = i + 1; j < vec.size(); ++j) {
                int a = vec[i], b = vec[j];
                if (a > b) std::swap(a, b);
                uint64_t pairKey = (static_cast<uint64_t>(a) << 32) | static_cast<uint32_t>(b);
                if (!seenPairs.insert(pairKey).second) continue;
                total += currentState.nodes[a].overlapArea(currentState.nodes[b]);
            }
        }
    }

    return total;
}

int CompactorSA::calcPowerPenalty() const {
    return calcPowerPenalty(currentState.nodes);
}

int CompactorSA::calcPowerPenalty(const std::vector<FacilityNode>& nodes) const {
    return OptimizerGeometry::calcPowerPenalty(nodes, ioLineConfig);
}

bool CompactorSA::isNodePoweredFast(const FacilityNode& node,
                                      const std::vector<FacilityNode>& nodes) const noexcept {
    const int nx0 = node.x;
    const int ny0 = node.y;
    const int nx1 = node.x + node.getW();
    const int ny1 = node.y + node.getH();
    for (int pIdx : pylonIndices_) {
        const auto& pylon = nodes[pIdx];
        const int reach = nodePowerReach_[pIdx];
        if (nx0 < pylon.x + pylon.getW() + reach &&
            nx1 > pylon.x - reach &&
            ny0 < pylon.y + pylon.getH() + reach &&
            ny1 > pylon.y - reach) {
            return true;
        }
    }
    return false;
}

int CompactorSA::calcPowerPenaltyFast(const std::vector<FacilityNode>& nodes) const noexcept {
    const size_t nCount = nodes.size();
    if (nCount != nodeConsumesPower_.size() || nCount != nodePowerReach_.size()) {
        return calcPowerPenalty(nodes);
    }
    int violations = 0;
    for (size_t i = 0; i < nCount; ++i) {
        if (!nodeConsumesPower_[i]) continue;
        if (!isNodePoweredFast(nodes[i], nodes)) {
            ++violations;
        }
    }
    return violations;
}

int CompactorSA::calcSingleValleyIOPenalty(const FacilityNode& node) const noexcept {
    if (!ioLineConfig || ioLineConfig->isWolong()) return 0;
    const bool hasNorth = ioLineConfig->northLength() > 0;
    const bool hasWest = ioLineConfig->westLength() > 0;
    if (!hasNorth && !hasWest) return 0;

    int minNodePenalty = std::numeric_limits<int>::max();
    const int longSide = std::max(node.baseW, node.baseH);
    if (hasNorth) {
        int p = std::abs(node.y);
        if (node.getW() < node.getH() || !OptimizerGeometry::isLoaderPortFacingDir(node, 0, 1)) {
            p += OptimizerGeometry::kInvalidValleyIOOrientationPenalty;
        }
        const int maxX = ioLineConfig->northLength() - std::max(node.getW(), longSide);
        if (node.x < 0) p += -node.x;
        else if (node.x > maxX) p += (node.x - maxX);
        minNodePenalty = std::min(minNodePenalty, p);
    }
    if (hasWest) {
        int p = std::abs(node.x);
        if (node.getH() < node.getW() || !OptimizerGeometry::isLoaderPortFacingDir(node, 1, 0)) {
            p += OptimizerGeometry::kInvalidValleyIOOrientationPenalty;
        }
        const int maxY = ioLineConfig->westLength() - std::max(node.getH(), longSide);
        if (node.y < 0) p += -node.y;
        else if (node.y > maxY) p += (node.y - maxY);
        minNodePenalty = std::min(minNodePenalty, p);
    }
    return (minNodePenalty == std::numeric_limits<int>::max()) ? 0 : minNodePenalty;
}

int CompactorSA::calcIOLinePenalty() const {
    return calcIOLinePenalty(currentState.nodes);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes) const {
    return calcIOLinePenalty(nodes, grid ? grid->width : -1, grid ? grid->height : -1);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes, int gridW, int gridH) const {
    return calcIOLinePenalty(nodes, activeNetsFor(currentState), gridW, gridH);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes,
                                   const std::vector<LogicNet>& activeNets,
                                   int gridW, int gridH) const {
    return OptimizerGeometry::calcIOLinePenalty(nodes, ioLineConfig, &activeNets, gridW, gridH);
}

std::vector<RoutedNet> CompactorSA::evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute,
                                                   const std::vector<LogicNet>& activeNets,
                                                   RouterWorkspace* workspace) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex_);
    RouterWorkspace* ws = workspace ? workspace : &sharedRouterWorkspace_;
    // Always use exact uncached routing for state refreshes/syncs to avoid stale-detour drift.
    return Router::routeAll(nodesToRoute, activeNets, grid->width, grid->height,
                            static_cast<float>(config.zeta),
                            config.enableDynamicPorts,
                            nullptr,
                            ws);
}

void CompactorSA::recalculateNetMetrics(int& outUnrouted, int& outBends) const {
    const auto& activeNets = activeNetsFor(currentState);
    // Routing is unscored when epsilon <= 0 (no route term in the energy), so unrouted nets are
    // not a violation in that mode. Counting them here used to make isValid() false for every
    // state, which silently emptied the best-valid-state path.
    outUnrouted = 0;
    outBends = 0;
    if (grid && !activeNets.empty() && config.epsilon > 0) {
        outUnrouted = static_cast<int>(activeNets.size());
        auto routes = evaluateRoutes(currentState.nodes, activeNets);
        computeRouteMetrics(routes, static_cast<int>(activeNets.size()), outUnrouted, outBends);
    }
}

std::vector<RoutedNet> CompactorSA::evaluateRoutesIncremental(const std::vector<FacilityNode>& nodesToRoute,
                                                              const std::vector<LogicNet>& activeNets,
                                                              int gridW, int gridH,
                                                              const std::vector<int>& changedNodeIndices,
                                                              const std::vector<std::vector<int>>& nodeToNets,
                                                              RouterWorkspace* workspace) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex_);
    for (int nodeIdx : changedNodeIndices) {
        if (nodeIdx >= 0 && nodeIdx < static_cast<int>(nodeToNets.size())) {
            for (int netIdx : nodeToNets[nodeIdx]) {
                routeCache_.invalidateNet(netIdx);
            }
        }
    }

    RouterWorkspace* ws = workspace ? workspace : &sharedRouterWorkspace_;
    return Router::routeAll(nodesToRoute, activeNets, gridW, gridH,
                            static_cast<float>(config.zeta),
                            config.enableDynamicPorts,
                            &routeCache_,
                            ws);
}
