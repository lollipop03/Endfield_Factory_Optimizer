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
} // namespace

int CompactorSA::calcWireLength() const {
    return calcWireLength(currentState.nodes);
}

int CompactorSA::calcWireLength(const std::vector<FacilityNode>& nodes, PortPairCache* cacheOverride) const {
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
    usedPorts.reserve(mappedNetIndices_.size() * 2 + 1);
    
    // Use thread-local cache if provided, otherwise use shared cache
    PortPairCache* cache = cacheOverride ? cacheOverride : &portCache_;

    for (size_t netIdx = 0; netIdx < mappedNetIndices_.size(); netIdx++) {
        const auto& netP = mappedNetIndices_[netIdx];
        const TransportKind netKind = (netIdx < mappedNetTransports_.size())
            ? mappedNetTransports_[netIdx]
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
    if (config.useSimplifiedWireLength) {
        return calcSimplifiedWireLength(nodes);
    }
    if (bypassPortCache) {
        PortPairCache scratch;
        return calcWireLength(nodes, &scratch);
    }
    return calcWireLength(nodes, cacheOverride);
}

int CompactorSA::calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes) const {
    int total = 0;
    for (size_t netIdx = 0; netIdx < mappedNetIndices_.size(); ++netIdx) {
        if (netIdx < mappedNetTransports_.size() &&
            mappedNetTransports_[netIdx] == TransportKind::UndergroundConduit) {
            continue;
        }
        const auto& netP = mappedNetIndices_[netIdx];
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

int CompactorSA::calcIOLinePenalty() const {
    return calcIOLinePenalty(currentState.nodes);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes) const {
    return calcIOLinePenalty(nodes, grid ? grid->width : -1, grid ? grid->height : -1);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes, int gridW, int gridH) const {
    return OptimizerGeometry::calcIOLinePenalty(nodes, ioLineConfig, nets, gridW, gridH);
}

std::vector<RoutedNet> CompactorSA::evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute,
                                                   RouterWorkspace* workspace) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex_);
    RouterWorkspace* ws = workspace ? workspace : &sharedRouterWorkspace_;
    // Always use exact uncached routing for state refreshes/syncs to avoid stale-detour drift.
    return Router::routeAll(nodesToRoute, *nets, grid->width, grid->height,
                            static_cast<float>(config.zeta),
                            config.enableDynamicPorts,
                            nullptr,
                            ws);
}

void CompactorSA::recalculateNetMetrics(int& outUnrouted, int& outBends) const {
    outUnrouted = nets ? (int)nets->size() : 0;
    outBends = 0;
    if (grid && nets && config.epsilon > 0) {
        auto routes = evaluateRoutes(currentState.nodes);
        computeRouteMetrics(routes, static_cast<int>(nets->size()), outUnrouted, outBends);
    }
}

std::vector<RoutedNet> CompactorSA::evaluateRoutesIncremental(const std::vector<FacilityNode>& nodesToRoute,
                                                              int gridW, int gridH,
                                                              const std::vector<int>& changedNodeIndices,
                                                              RouterWorkspace* workspace) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex_);
    for (int nodeIdx : changedNodeIndices) {
        if (nodeIdx >= 0 && nodeIdx < static_cast<int>(nodeIdxToNets_.size())) {
            for (int netIdx : nodeIdxToNets_[nodeIdx]) {
                routeCache_.invalidateNet(netIdx);
            }
        }
    }

    RouterWorkspace* ws = workspace ? workspace : &sharedRouterWorkspace_;
    return Router::routeAll(nodesToRoute, *nets, gridW, gridH,
                            static_cast<float>(config.zeta),
                            config.enableDynamicPorts,
                            &routeCache_,
                            ws);
}
