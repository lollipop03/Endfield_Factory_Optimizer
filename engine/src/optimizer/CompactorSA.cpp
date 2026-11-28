/** 
 * @file CompactorSA.cpp - Simulated Annealing core optimization loop. 
 * MT-SA strategy adapted from: 
 * Vales et al. (2003), "A parallel optimization approach for controlling 
 * allele diversity in conservation schemes," Mathematical Biosciences.
 */
#include "optimizer/CompactorSA.h"
#include "core/Debug.h"
#include "optimizer/Router.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
constexpr int kNoPortDistance = std::numeric_limits<int>::max();
constexpr int kInvalidBusPortAttachmentPenalty = 15;
constexpr int kInvalidBusSectionAttachmentPenalty = 10;
constexpr int kInvalidLoaderBusAttachmentPenalty = 8;
constexpr int kInvalidValleyIOOrientationPenalty = 8;

bool isLoaderPortFacingDir(const FacilityNode& node, int wantDx, int wantDy) {
    const auto outs = node.getWorldOutputs();
    const auto ins = node.getWorldInputs();
    if (outs.empty() && ins.empty()) return true;
    for (const auto& p : outs) {
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    for (const auto& p : ins) {
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    return true;
}

int preferredValleyRotation(const FacilityNode& node, bool isNorth) {
    // Try all 4 rotations to find one with long side flush and port facing into grid.
    const int wantDx = isNorth ? 0 : 1;
    const int wantDy = isNorth ? 1 : 0;
    for (int rot : {0, 90, 180, 270}) {
        FacilityNode probe = node;
        probe.rotation = rot;
        probe.invalidatePortCache();
        const bool longAligned = isNorth ? (probe.getW() >= probe.getH()) : (probe.getH() >= probe.getW());
        if (longAligned && isLoaderPortFacingDir(probe, wantDx, wantDy)) {
            return rot;
        }
    }
    return node.rotation;
}

enum class Side {
    Top,
    Bottom,
    Left,
    Right
};

struct WolongAttachmentAnalysis {
    bool hasBusEntities = false;
    int structuralPenalty = 0;
    std::unordered_set<int> validPortNodeIds;
    std::unordered_set<int> validSectionNodeIds;
};

bool occupiesCell(const FacilityNode& node, int cx, int cy) {
    return cx >= node.x && cx < node.x + node.getW() &&
           cy >= node.y && cy < node.y + node.getH();
}

std::vector<std::pair<int, int>> adjacentCellsForSide(const FacilityNode& node, Side side) {
    std::vector<std::pair<int, int>> cells;
    if (side == Side::Top || side == Side::Bottom) {
        cells.reserve(node.getW());
        const int y = (side == Side::Top) ? node.y - 1 : node.y + node.getH();
        for (int x = node.x; x < node.x + node.getW(); ++x) {
            cells.emplace_back(x, y);
        }
    } else {
        cells.reserve(node.getH());
        const int x = (side == Side::Left) ? node.x - 1 : node.x + node.getW();
        for (int y = node.y; y < node.y + node.getH(); ++y) {
            cells.emplace_back(x, y);
        }
    }
    return cells;
}

bool isLoaderAttachedToTarget(const FacilityNode& loader, const FacilityNode& target) {
    if (loader.overlaps(target)) return false;

    const int w = loader.getW();
    const int h = loader.getH();
    const bool longHorizontal = w >= h;

    if (longHorizontal) {
        auto isEdgeCovered = [&](int y) {
            for (int x = loader.x; x < loader.x + w; ++x) {
                if (!occupiesCell(target, x, y)) return false;
            }
            return true;
        };
        return isEdgeCovered(loader.y - 1) || isEdgeCovered(loader.y + h);
    }

    auto isEdgeCovered = [&](int x) {
        for (int y = loader.y; y < loader.y + h; ++y) {
            if (!occupiesCell(target, x, y)) return false;
        }
        return true;
    };
    return isEdgeCovered(loader.x - 1) || isEdgeCovered(loader.x + w);
}

std::vector<std::pair<int, int>> collectWolongLoaderMoveCandidates(
    const FacilityNode& loader,
    const std::vector<FacilityNode>& nodes) {
    std::vector<std::pair<int, int>> candidates;
    std::unordered_set<int64_t> seen;
    seen.reserve(nodes.size() * 8);

    auto addCandidate = [&](int x, int y) {
        const int64_t key = (static_cast<int64_t>(x) << 32) ^ static_cast<uint32_t>(y);
        if (seen.insert(key).second) {
            candidates.emplace_back(x, y);
        }
    };

    for (const auto& target : nodes) {
        if (!isDepotBusType(target.typeId)) continue;

        for (int candX = target.x - loader.getW(); candX <= target.x + target.getW(); ++candX) {
            for (int candY = target.y - loader.getH(); candY <= target.y + target.getH(); ++candY) {
                FacilityNode probe = loader;
                probe.x = candX;
                probe.y = candY;
                if (probe.overlaps(target)) continue;
                if (isLoaderAttachedToTarget(probe, target)) {
                    addCandidate(candX, candY);
                }
            }
        }
    }
    return candidates;
}

WolongAttachmentAnalysis analyzeWolongAttachments(const std::vector<FacilityNode>& nodes) {
    WolongAttachmentAnalysis analysis;
    std::vector<int> portIndices;
    std::vector<int> sectionIndices;
    portIndices.reserve(nodes.size());
    sectionIndices.reserve(nodes.size());

    for (size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        if (isDepotBusPortType(node.typeId)) {
            portIndices.push_back(static_cast<int>(i));
        } else if (isDepotBusSectionType(node.typeId)) {
            sectionIndices.push_back(static_cast<int>(i));
        }
    }

    analysis.hasBusEntities = !portIndices.empty() || !sectionIndices.empty();
    if (!analysis.hasBusEntities) return analysis;

    for (int portIdx : portIndices) {
        const auto& port = nodes[portIdx];
        bool portHasValidSide = false;

        for (Side side : {Side::Top, Side::Bottom, Side::Left, Side::Right}) {
            const auto sideCells = adjacentCellsForSide(port, side);
            int coveringSection = -1;
            bool sideValid = true;

            for (const auto& cell : sideCells) {
                int matchedSection = -1;
                for (int secIdx : sectionIndices) {
                    if (!occupiesCell(nodes[secIdx], cell.first, cell.second)) continue;
                    if (matchedSection != -1) {
                        matchedSection = -2; // overlap by multiple sections
                        break;
                    }
                    matchedSection = secIdx;
                }

                if (matchedSection < 0) {
                    sideValid = false;
                    break;
                }
                if (coveringSection == -1) {
                    coveringSection = matchedSection;
                } else if (coveringSection != matchedSection) {
                    sideValid = false; // side is split between multiple sections
                    break;
                }
            }

            if (sideValid && coveringSection >= 0) {
                portHasValidSide = true;
                analysis.validSectionNodeIds.insert(nodes[coveringSection].id);
            }
        }

        if (portHasValidSide) {
            analysis.validPortNodeIds.insert(port.id);
        } else {
            analysis.structuralPenalty += kInvalidBusPortAttachmentPenalty;
        }
    }

    for (int secIdx : sectionIndices) {
        const auto& section = nodes[secIdx];
        if (!analysis.validSectionNodeIds.count(section.id)) {
            analysis.structuralPenalty += kInvalidBusSectionAttachmentPenalty;
        }
    }

    return analysis;
}

void computeRouteMetrics(const std::vector<RoutedNet>& routes,
                         int totalNets,
                         int& outUnrouted,
                         int& outBends) {
    outUnrouted = 0;
    outBends = 0;

    for (const auto& route : routes) {
        if (route.success) {
            outBends += route.bends;
        } else {
            ++outUnrouted;
        }
    }

    if (static_cast<int>(routes.size()) < totalNets) {
        outUnrouted += totalNets - static_cast<int>(routes.size());
    }
    if (outUnrouted > totalNets) {
        outUnrouted = totalNets;
    }
}
} // namespace

void CompactorSA::init(const std::vector<FacilityNode>& n, const std::vector<LogicNet>& ne, FixedOutlineGrid& g, const IOLineConfig* ioCfg) {
    DEBUG_LOG("SA", "Initializing optimizer with " << n.size() << " nodes, " << ne.size() << " nets");
    DEBUG_LOG("SA", "Grid dimensions: " << g.width << "x" << g.height);
    
    currentState.nodes = n;
    nets = &ne;
    grid = &g;
    ioLineConfig = ioCfg;

    mappedNetIndices.clear();
    for (const auto& net : ne) {
        int s = -1, d = -1;
        for (size_t i = 0; i < currentState.nodes.size(); i++) {
            if (currentState.nodes[i].id == net.srcId) s = (int)i;
            if (currentState.nodes[i].id == net.dstId) d = (int)i;
        }
        if (s != -1 && d != -1) mappedNetIndices.push_back({s, d});
    }

    initialState_ = currentState.nodes;
    portCache.clear(); // Clear port cache on init
    {
        std::lock_guard<std::mutex> lock(routeCacheMutex);
        routeCache.clear();
    }
    routeBuffer.clear();
    nodeSnapshots.clear();
    routeBuffer.reserve(ne.size());
    nodeSnapshots.reserve(n.size());
    refreshState();
    
    DEBUG_LOG("SA", "Initial state energy: " << currentState.energy);
    DEBUG_LOG("SA", "  Overlap: " << currentState.curOverlap 
              << " | OOB: " << currentState.curOOB 
              << " | Unrouted: " << currentState.curUnrouted);
    
    bestState.clear();
    bestValidState.clear();
    iterationCount = 0;
    temperature = config.initialTemp;
    isRunning = false;
}

void CompactorSA::getLatestNodes(std::vector<FacilityNode>& outNodes) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex);
    outNodes = currentState.nodes;
}

void CompactorSA::getLatestRouting(std::vector<RoutedNet>& outRouting) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex);
    outRouting = currentState.routing;
}

void CompactorSA::getLatestState(std::vector<FacilityNode>& outNodes, std::vector<RoutedNet>& outRouting) const {
    std::shared_lock<std::shared_mutex> lock(stateMutex);
    outNodes = currentState.nodes;
    outRouting = currentState.routing;
}

CompactorSA::StatsSnapshot CompactorSA::getStatsSnapshot() const {
    std::shared_lock<std::shared_mutex> lock(stateMutex);
    StatsSnapshot snap;
    snap.temperature = temperature;
    snap.energy = currentState.energy;
    snap.hasBest = !bestState.nodes.empty();
    snap.bestEnergy = snap.hasBest ? bestState.energy : std::numeric_limits<int64_t>::max();
    snap.hasBestValid = !bestValidState.nodes.empty() && bestValidState.isValid();
    snap.bestValidGridW = bestValidState.gridW;
    snap.bestValidGridH = bestValidState.gridH;
    snap.gridW = grid ? grid->width : currentState.gridW;
    snap.gridH = grid ? grid->height : currentState.gridH;
    snap.isValid = currentState.isValid();
    snap.wireLen = currentState.curWireLen;
    snap.overlap = currentState.curOverlap;
    snap.oob = currentState.curOOB;
    snap.unrouted = currentState.curUnrouted;
    snap.bends = currentState.curBends;
    snap.powerPenalty = currentState.curPowerPenalty;
    snap.ioLinePenalty = currentState.curIOLinePenalty;
    return snap;
}

void CompactorSA::prepareParallelRun() {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    temperature = config.initialTemp;
    iterationCount.store(0, std::memory_order_relaxed);
    refreshStateUnlocked();
    snapshotState = currentState.nodes;
    updateBestStatesUnlocked(currentState);
}

void CompactorSA::start() {
    DEBUG_LOG("SA", "Starting optimization");
    DEBUG_LOG("SA", "Temperature: " << config.initialTemp << " | Cooling: " << config.coolingRate);
    
    isRunning = true;
    iterationCount = 0;
    
    // Don't clear if loaded from a saved layout (preserve user's work)
    if (bestState.nodes.empty()) bestState.clear();
    if (bestValidState.nodes.empty()) bestValidState.clear();

    // If no best state exists, save current
    refreshState();
    if (bestState.nodes.empty() || currentState.energy < bestState.energy) {
        bestState = currentState;
    }
    
    if (currentState.isValid()) {
        bool updateValid = bestValidState.nodes.empty();
        if (!updateValid) {
            int curArea = currentState.gridW * currentState.gridH;
            int bestArea = bestValidState.gridW * bestValidState.gridH;
            if (curArea < bestArea || (curArea == bestArea && currentState.energy < bestValidState.energy)) {
                updateValid = true;
            }
        }
        if (updateValid) {
            bestValidState = currentState;
            DEBUG_LOG("SA", "Initial state is valid, saved as best valid state (energy: " << currentState.energy << ")");
        }
    } else if (!bestValidState.nodes.empty()) {
        DEBUG_LOG("SA", "Preserving existing best valid state (energy: " << bestValidState.energy << ")");
    }

    snapshotState = currentState.nodes;
}

void CompactorSA::stop() {
    isRunning = false;
}

void CompactorSA::reset() {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    isRunning = false;
    currentState.nodes = initialState_;
    temperature = config.initialTemp;
    iterationCount = 0;
    
    refreshStateUnlocked();
    bestState.clear();
    bestValidState.clear();
    snapshotState.clear();
}

void CompactorSA::restoreSnapshot() {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    isRunning = false;
    if (!snapshotState.empty()) {
        currentState.nodes = snapshotState;
        
        refreshStateUnlocked();
        iterationCount = 0;
    }
}

bool CompactorSA::hasBestValidState() const {
    return !bestValidState.nodes.empty() && bestValidState.isValid();
}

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
    usedPorts.reserve(mappedNetIndices.size() * 2 + 1);
    
    // Use thread-local cache if provided, otherwise use shared cache
    PortPairCache* cache = cacheOverride ? cacheOverride : &portCache;

    for (size_t netIdx = 0; netIdx < mappedNetIndices.size(); netIdx++) {
        const auto& netP = mappedNetIndices[netIdx];
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];

        auto aOuts = a.getWorldOutputs();
        auto bIns = b.getWorldInputs();
        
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
            
            // Validate cached indices are still valid
            if (srcIdx >= 0 && srcIdx < (int)aOuts.size() && 
                dstIdx >= 0 && dstIdx < (int)bIns.size()) {
                const auto& po = aOuts[srcIdx];
                const auto& pi = bIns[dstIdx];
                
                if (!isUsed(a.id, srcIdx, true) && !isUsed(b.id, dstIdx, false)) {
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
                if (isUsed(a.id, (int)srcIdx, true)) continue;
                
                for (size_t dstIdx = 0; dstIdx < bIns.size(); dstIdx++) {
                    const auto& pi = bIns[dstIdx];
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

int CompactorSA::calcSimplifiedWireLength() const {
    return calcSimplifiedWireLength(currentState.nodes);
}

int CompactorSA::calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes) const {
    int total = 0;
    for (const auto& netP : mappedNetIndices) {
        const auto& a = nodes[netP.first];
        const auto& b = nodes[netP.second];
        total += std::abs(a.x - b.x) + std::abs(a.y - b.y);
    }
    return total;
}

int CompactorSA::calcOverlapArea() const {
    constexpr int kCellSize = 8;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    std::unordered_map<uint64_t, std::vector<int>> buckets;
    buckets.reserve(currentState.nodes.size() * 2 + 1);

    for (int i = 0; i < (int)currentState.nodes.size(); ++i) {
        const auto& n = currentState.nodes[i];
        int x0 = n.x / kCellSize;
        int y0 = n.y / kCellSize;
        int x1 = (n.x + n.getW()) / kCellSize;
        int y1 = (n.y + n.getH()) / kCellSize;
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

int CompactorSA::calcOverlapAreaForNode(const FacilityNode& node, int skipIdx) const {
    constexpr int kCellSize = 8;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    std::unordered_map<uint64_t, std::vector<int>> buckets;
    buckets.reserve(currentState.nodes.size() * 2 + 1);

    for (int i = 0; i < (int)currentState.nodes.size(); ++i) {
        if (i == skipIdx) continue;
        const auto& n = currentState.nodes[i];
        int x0 = n.x / kCellSize;
        int y0 = n.y / kCellSize;
        int x1 = (n.x + n.getW()) / kCellSize;
        int y1 = (n.y + n.getH()) / kCellSize;
        for (int by = y0; by <= y1; ++by) {
            for (int bx = x0; bx <= x1; ++bx) {
                buckets[key(bx, by)].push_back(i);
            }
        }
    }

    std::unordered_set<int> candidates;
    int nx0 = node.x / kCellSize;
    int ny0 = node.y / kCellSize;
    int nx1 = (node.x + node.getW()) / kCellSize;
    int ny1 = (node.y + node.getH()) / kCellSize;
    for (int by = ny0; by <= ny1; ++by) {
        for (int bx = nx0; bx <= nx1; ++bx) {
            auto it = buckets.find(key(bx, by));
            if (it == buckets.end()) continue;
            for (int idx : it->second) candidates.insert(idx);
        }
    }

    int total = 0;
    for (int idx : candidates) {
        total += node.overlapArea(currentState.nodes[idx]);
    }
    return total;
}


int CompactorSA::calcPowerPenalty() const {
    return calcPowerPenalty(currentState.nodes);
}

int CompactorSA::calcPowerPenalty(const std::vector<FacilityNode>& nodes) const {
    auto floorDiv = [](int value, int divisor) {
        if (value >= 0) return value / divisor;
        return -(((-value) + divisor - 1) / divisor);
    };

    constexpr int kCellSize = 12;
    int violations = 0;
    std::vector<const FacilityNode*> pylons;
    std::unordered_map<uint64_t, std::vector<const FacilityNode*>> pylonBuckets;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    for (const auto& n : nodes) {
        if (n.typeId != PYLON_ID) continue;
        pylons.push_back(&n);
        int cx = n.x + n.getW() / 2;
        int cy = n.y + n.getH() / 2;
        pylonBuckets[key(floorDiv(cx, kCellSize), floorDiv(cy, kCellSize))].push_back(&n);
    }

    for (const auto& n : nodes) {
        if (n.typeId == PYLON_ID) continue;
        const auto* ft = GameData::instance().getFacilityType(n.typeId);
        if (!ft || ft->powerConsumption <= 0) continue;

        bool powered = false;

        int queryMinX = floorDiv(n.x - (int)PYLON_RANGE, kCellSize);
        int queryMaxX = floorDiv(n.x + n.getW() + (int)PYLON_RANGE, kCellSize);
        int queryMinY = floorDiv(n.y - (int)PYLON_RANGE, kCellSize);
        int queryMaxY = floorDiv(n.y + n.getH() + (int)PYLON_RANGE, kCellSize);

        for (int by = queryMinY; by <= queryMaxY && !powered; ++by) {
            for (int bx = queryMinX; bx <= queryMaxX && !powered; ++bx) {
                auto it = pylonBuckets.find(key(bx, by));
                if (it == pylonBuckets.end()) continue;
                for (const auto* p : it->second) {
            // Create a temporary node representing the pylon's power range
                    FacilityNode rangeNode;
                    rangeNode.x = p->x - (int)PYLON_RANGE + 1;
                    rangeNode.y = p->y - (int)PYLON_RANGE + 1;
                    rangeNode.baseW = p->getW() + 2 * ((int)PYLON_RANGE - 1);
                    rangeNode.baseH = p->getH() + 2 * ((int)PYLON_RANGE - 1);
                    rangeNode.rotation = 0;

            // Check if facility overlaps with pylon's power range
                    if (n.overlapArea(rangeNode) > 0) {
                        powered = true;
                        break;
                    }
                }
            }
        }

        if (!powered) violations += 1;
    }
    return violations;
}

int CompactorSA::calcIOLinePenalty() const {
    return calcIOLinePenalty(currentState.nodes);
}

int CompactorSA::calcIOLinePenalty(const std::vector<FacilityNode>& nodes) const {
    if (!ioLineConfig) return 0;

    int totalPenalty = 0;
    const bool hasValleyLines = (ioLineConfig->northLength() > 0 || ioLineConfig->westLength() > 0);
    const auto wolong = analyzeWolongAttachments(nodes);
    const bool hasWolongIO = wolong.hasBusEntities;
    if (!hasValleyLines && !hasWolongIO) return 0;

    totalPenalty += wolong.structuralPenalty;
    std::vector<const FacilityNode*> validWolongTargets;
    if (hasWolongIO) {
        validWolongTargets.reserve(nodes.size());
        for (const auto& target : nodes) {
            if (!isDepotBusType(target.typeId)) continue;
            if (isDepotBusPortType(target.typeId) && !wolong.validPortNodeIds.count(target.id)) continue;
            if (isDepotBusSectionType(target.typeId) && !wolong.validSectionNodeIds.count(target.id)) continue;
            validWolongTargets.push_back(&target);
        }
    }

    for (const auto& n : nodes) {
        if (isLoaderOrUnloaderType(n.typeId)) {
            int minNodePenalty = std::numeric_limits<int>::max();

            // Check North Line attachment (horizontal at y=0, longer side flush, port facing South)
            if (hasValleyLines && ioLineConfig->northLength() > 0) {
                int p = 0;
                p += std::abs(n.y); // Must be flush with y=0

                const int longSide = std::max(n.baseW, n.baseH);
                if (n.getW() < n.getH()) {
                    p += kInvalidValleyIOOrientationPenalty; // Must attach with longer side along N-IO
                } else if (!isLoaderPortFacingDir(n, 0, 1)) {
                    p += kInvalidValleyIOOrientationPenalty; // Port must face South (into grid)
                }

                const int maxX = ioLineConfig->northLength() - std::max(n.getW(), longSide);
                if (n.x < 0) p += -n.x;
                else if (n.x > maxX) p += (n.x - maxX);

                minNodePenalty = std::min(minNodePenalty, p);
            }

            // Check West Line attachment (vertical at x=0, longer side flush, port facing East)
            if (hasValleyLines && ioLineConfig->westLength() > 0) {
                int p = 0;
                p += std::abs(n.x); // Must be flush with x=0

                const int longSide = std::max(n.baseW, n.baseH);
                if (n.getH() < n.getW()) {
                    p += kInvalidValleyIOOrientationPenalty; // Must attach with longer side along W-IO
                } else if (!isLoaderPortFacingDir(n, 1, 0)) {
                    p += kInvalidValleyIOOrientationPenalty; // Port must face East (into grid)
                }

                const int maxY = ioLineConfig->westLength() - std::max(n.getH(), longSide);
                if (n.y < 0) p += -n.y;
                else if (n.y > maxY) p += (n.y - maxY);

                minNodePenalty = std::min(minNodePenalty, p);
            }

            if (hasWolongIO) {
                bool attachedToValidWolongTarget = false;
                for (const auto* target : validWolongTargets) {
                    if (isLoaderAttachedToTarget(n, *target)) {
                        attachedToValidWolongTarget = true;
                        break;
                    }
                }
                minNodePenalty = std::min(minNodePenalty,
                                          attachedToValidWolongTarget ? 0 : kInvalidLoaderBusAttachmentPenalty);
            }

            // Only add penalty if a valid attachment position was found
            if (minNodePenalty != std::numeric_limits<int>::max()) {
                totalPenalty += minNodePenalty;
            }
        }
    }
    return totalPenalty;
}

std::vector<RoutedNet> CompactorSA::evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute) const {
    std::lock_guard<std::mutex> lock(routeCacheMutex);
    routeBuffer = Router::routeAll(nodesToRoute, *nets, grid->width, grid->height,
                                   static_cast<float>(config.zeta),
                                   config.enableDynamicPorts,
                                   &routeCache);
    return routeBuffer;
}

void CompactorSA::recalculateNetMetrics(int& outUnrouted, int& outBends) const {
    outUnrouted = nets ? (int)nets->size() : 0;
    outBends = 0;
    if (grid && nets && config.epsilon > 0) {
        auto routes = evaluateRoutes(currentState.nodes);
        computeRouteMetrics(routes, static_cast<int>(nets->size()), outUnrouted, outBends);
    }
}

void CompactorSA::syncState(const std::vector<FacilityNode>& externalNodes, const std::vector<RoutedNet>& routedNets) {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    currentState.nodes = externalNodes;
    currentState.routing = routedNets;
    
    // Basic stats from nodes - all return int now
    currentState.curWireLen = calcWireLength();
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.curIOLinePenalty = calcIOLinePenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;

    // Routing stats
    if (!routedNets.empty()) {
        computeRouteMetrics(routedNets,
                            static_cast<int>(nets->size()),
                            currentState.curUnrouted,
                            currentState.curBends);
    } else {
        recalculateNetMetrics(currentState.curUnrouted, currentState.curBends);
    }

    currentState.energy = (int64_t)config.alpha * currentState.curWireLen + 
                          (int64_t)config.beta * currentState.curOverlap + 
                          (int64_t)config.gamma * currentState.curOOB + 
                          (int64_t)config.epsilon * currentState.curUnrouted + 
                          (int64_t)config.zeta * currentState.curBends + 
                          (int64_t)config.theta * currentState.curPowerPenalty +
                          (int64_t)config.iota * currentState.curIOLinePenalty;
}

void CompactorSA::setGridDimensionsThreadSafe(int width, int height, bool reheatIfValid) {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    if (!grid) return;
    grid->width = width;
    grid->height = height;
    currentState.gridW = grid->width;
    currentState.gridH = grid->height;
    if (reheatIfValid && currentState.isValid()) {
        temperature = std::max(temperature * 2.0f, config.initialTemp);
    }
}

void CompactorSA::updateBestStatesUnlocked(const LayoutState& candidate) {
    if (bestState.nodes.empty() || candidate.energy < bestState.energy) {
        bestState = candidate;
    }

    if (candidate.isValid()) {
        bool updateValid = bestValidState.nodes.empty();
        if (!updateValid) {
            const int curArea = candidate.gridW * candidate.gridH;
            const int bestArea = bestValidState.gridW * bestValidState.gridH;
            if (curArea < bestArea || (curArea == bestArea && candidate.energy < bestValidState.energy)) {
                updateValid = true;
            }
        }
        if (updateValid) {
            bestValidState = candidate;
        }
    }
}

bool CompactorSA::tryAutoShrinkStepLocked(int minGridSize, int alternationPeriod) {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    if (!grid) return false;

    minGridSize = std::max(minGridSize, 1);
    alternationPeriod = std::max(alternationPeriod, 1);
    if (!currentState.isValid()) return false;

    const bool canShrinkW = grid->width > minGridSize;
    const bool canShrinkH = grid->height > minGridSize;
    if (!canShrinkW && !canShrinkH) return false;

    const int originalW = grid->width;
    const int originalH = grid->height;
    const LayoutState originalState = currentState;
    const int iter = std::max(0, iterationCount.load());
    const bool preferWidth = ((iter / alternationPeriod) % 2) == 0;

    auto tryAxis = [&](bool shrinkWidth) {
        if ((shrinkWidth && !canShrinkW) || (!shrinkWidth && !canShrinkH)) return false;
        grid->width = shrinkWidth ? (originalW - 1) : originalW;
        grid->height = shrinkWidth ? originalH : (originalH - 1);
        currentState.gridW = grid->width;
        currentState.gridH = grid->height;

        refreshStateUnlocked();
        if (!currentState.isValid()) return false;

        updateBestStatesUnlocked(currentState);
        return true;
    };

    if (tryAxis(preferWidth)) return true;
    if (tryAxis(!preferWidth)) return true;

    grid->width = originalW;
    grid->height = originalH;
    currentState = originalState;
    return false;
}

void CompactorSA::refreshStateUnlocked() {
    currentState.curWireLen = calcWireLength();
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes) : 0;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.curIOLinePenalty = calcIOLinePenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;
    
    if (grid && nets && config.epsilon > 0) {
        currentState.routing = evaluateRoutes(currentState.nodes);
        computeRouteMetrics(currentState.routing,
                            static_cast<int>(nets->size()),
                            currentState.curUnrouted,
                            currentState.curBends);
    } else {
        currentState.routing.clear();
        currentState.curUnrouted = nets ? (int)nets->size() : 0;
        currentState.curBends = 0;
    }
    
    currentState.energy = (int64_t)config.alpha * currentState.curWireLen + 
                          (int64_t)config.beta * currentState.curOverlap + 
                          (int64_t)config.gamma * currentState.curOOB + 
                          (int64_t)config.epsilon * currentState.curUnrouted + 
                          (int64_t)config.zeta * currentState.curBends + 
                          (int64_t)config.theta * currentState.curPowerPenalty +
                          (int64_t)config.iota * currentState.curIOLinePenalty;
}

void CompactorSA::refreshState() {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    refreshStateUnlocked();
}

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !nets || !grid) return;
    if (temperature < config.minTemperature) {
        stopAndRestoreBest();
        return;
    }

    int n = (int)currentState.nodes.size();
    if (n == 0) return;

    const auto sliceStart = std::chrono::steady_clock::now();
    constexpr auto kMaxSlice = std::chrono::milliseconds(12);

    for (int step = 0; step < stepsPerFrame; step++) {
        perturbRandom();
        temperature *= config.coolingRate;
        iterationCount++;

        if (temperature < config.minTemperature) {
            stopAndRestoreBest();
            break;
        }

        // Keep GUI responsive by avoiding long single-frame SA batches.
        if ((step & 15) == 15 && (std::chrono::steady_clock::now() - sliceStart) >= kMaxSlice) {
            break;
        }
    }
}

void CompactorSA::runHeadless(int totalSteps) {
    if (!nets || !grid) return;
    for (int i = 0; i < totalSteps; i++) {
        perturbRandom();
        temperature *= config.coolingRate;
        iterationCount++;
        if (temperature < config.minTemperature) {
            stopAndRestoreBest();
            return;
        }
    }

    stopAndRestoreBest();
}

void CompactorSA::stopAndRestoreBest() {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    if (!bestValidState.nodes.empty() && bestValidState.isValid()) {
        DEBUG_LOG("SA", "RESTORING BEST VALID STATE | Energy: " << bestValidState.energy 
                  << " | Nodes: " << bestValidState.nodes.size()
                  << " | Routing: " << bestValidState.routing.size()
                  << " | Grid: " << bestValidState.gridW << "x" << bestValidState.gridH);
        currentState = bestValidState;
        if (grid && bestValidState.gridW > 0 && bestValidState.gridH > 0) {
            grid->width = bestValidState.gridW;
            grid->height = bestValidState.gridH;
        }
    } else if (!bestState.nodes.empty()) {
        DEBUG_LOG("SA", "No valid state found. Restoring BEST STATE | Energy: " << bestState.energy);
        currentState = bestState;
        if (grid && bestState.gridW > 0 && bestState.gridH > 0) {
            grid->width = bestState.gridW;
            grid->height = bestState.gridH;
        }
    } else {
        DEBUG_LOG("SA", "WARNING: No best state found during optimization - keeping current state");
    }
    isRunning = false;
}

void CompactorSA::perturbRandom() {
    ThreadState ts;
    {
        std::shared_lock<std::shared_mutex> lock(stateMutex);
        static_cast<LayoutState&>(ts) = currentState;
    }

    perturbLocal(ts, temperature, rng_);

    {
        std::unique_lock<std::shared_mutex> lock(stateMutex);
        currentState = ts;
        updateBestStatesUnlocked(currentState);
    }
}

void CompactorSA::perturbLocal(ThreadState& state, float T, std::mt19937& localRng, RouteCache* routeCacheOverride) {
    int gridW = -1;
    int gridH = -1;
    {
        std::shared_lock<std::shared_mutex> gridReadLock(stateMutex);
        if (grid) {
            gridW = grid->width;
            gridH = grid->height;
        }
    }
    const bool hasGrid = (gridW > 0 && gridH > 0);
    FixedOutlineGrid localGrid = hasGrid ? FixedOutlineGrid(gridW, gridH) : FixedOutlineGrid();

    int n = (int)state.nodes.size();
    if (n == 0) return;

    std::uniform_int_distribution<int> nodeDist(0, n - 1);
    std::uniform_int_distribution<int> actionDist(0, 2);
    int action = actionDist(localRng);

    int idxA = nodeDist(localRng);
    int idxB = nodeDist(localRng);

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

    const char* actionName = (action == 0) ? "SWAP" : (action == 1) ? "ROTATE" : "MOVE";
    
    switch (action) {
        case 0: {
            // Swap positions of two random nodes
            if (idxA != idxB) {
                std::swap(state.nodes[idxA].x, state.nodes[idxB].x);
                std::swap(state.nodes[idxA].y, state.nodes[idxB].y);
                state.nodes[idxA].invalidatePortCache();
                state.nodes[idxB].invalidatePortCache();
            } else return;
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
                struct IOCandidate {
                    int x;
                    int y;
                    int rotation;
                };
                std::vector<IOCandidate> ioCandidates;
                std::unordered_set<int64_t> seen;
                seen.reserve(128);

                auto addCandidate = [&](int x, int y, int rot) {
                    const int64_t key = ((static_cast<int64_t>(x) & 0xFFFF) << 32) ^
                                        ((static_cast<int64_t>(y) & 0xFFFF) << 16) ^
                                        (static_cast<int64_t>(rot) & 0xFFFF);
                    if (seen.insert(key).second) {
                        ioCandidates.push_back({x, y, rot});
                    }
                };

                const int longSide = std::max(state.nodes[idxA].baseW, state.nodes[idxA].baseH);

                if (ioLineConfig->northLength() > 0) {
                    const int northRot = preferredValleyRotation(state.nodes[idxA], /*isNorth=*/true);
                    const int len = std::min(ioLineConfig->northLength(), localGrid.width);
                    const int maxX = len - longSide;
                    for (int x = 0; x <= maxX; ++x) {
                        addCandidate(x, 0, northRot);
                    }
                }

                if (ioLineConfig->westLength() > 0) {
                    const int westRot = preferredValleyRotation(state.nodes[idxA], /*isNorth=*/false);
                    const int len = std::min(ioLineConfig->westLength(), localGrid.height);
                    const int maxY = len - longSide;
                    for (int y = 0; y <= maxY; ++y) {
                        addCandidate(0, y, westRot);
                    }
                }

                const bool hasWolongBus = std::any_of(
                    state.nodes.begin(), state.nodes.end(),
                    [](const FacilityNode& node) { return isDepotBusType(node.typeId); });
                if (hasWolongBus) {
                    const auto wolongCandidates = collectWolongLoaderMoveCandidates(state.nodes[idxA], state.nodes);
                    for (const auto& p : wolongCandidates) {
                        addCandidate(p.first, p.second, state.nodes[idxA].rotation);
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
            } else {
                state.nodes[idxA].x = xDist(localRng);
                state.nodes[idxA].y = yDist(localRng);
            }
            state.nodes[idxA].invalidatePortCache();
            break;
        }
    }

    // Route-cache invalidation by affected node IDs (keeps cache bounded without full clear).
    auto invalidateByNodeId = [&](RouteCache& cacheRef, int nodeId) {
        for (size_t i = 0; i < nets->size(); ++i) {
            const auto& net = (*nets)[i];
            if (net.srcId == nodeId || net.dstId == nodeId) {
                cacheRef.invalidateNet((int)i);
            }
        }
    };

    if (routeCacheOverride != nullptr) {
        invalidateByNodeId(*routeCacheOverride, state.nodes[idxA].id);
        if (action == 0 && idxA != idxB) invalidateByNodeId(*routeCacheOverride, state.nodes[idxB].id);
    } else {
        std::lock_guard<std::mutex> lock(routeCacheMutex);
        invalidateByNodeId(routeCache, state.nodes[idxA].id);
        if (action == 0 && idxA != idxB) invalidateByNodeId(routeCache, state.nodes[idxB].id);
    }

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
    int nextOOB = hasGrid ? localGrid.calcOutOfBoundsPenalty(state.nodes) : 0;
    
    // Wire length and Routing are still bottleneck O(N) or worse
    // Use thread-local portCache from state to avoid data races in MT mode
    int nextWireLen = config.useSimplifiedWireLength
        ? calcSimplifiedWireLength(state.nodes)
        : calcWireLength(state.nodes, &state.portCache);
    
    int nextPower = calcPowerPenalty(state.nodes);
    int nextIOLine = calcIOLinePenalty(state.nodes);
    
    // ALWAYS do full A* routing - no lazy estimation
    // A* can fail even for close nodes, so we must know the true routing state
    std::vector<int> changedNodeIds;
    changedNodeIds.push_back(state.nodes[idxA].id);
    if (action == 0 && idxA != idxB) changedNodeIds.push_back(state.nodes[idxB].id);
    
    std::vector<RoutedNet> routes;
    if (routeCacheOverride != nullptr) {
        routes = Router::routeAll(state.nodes, *nets, localGrid.width, localGrid.height,
                                  static_cast<float>(config.zeta),
                                  config.enableDynamicPorts,
                                  routeCacheOverride);
    } else {
        routes = evaluateRoutesIncremental(state.nodes, changedNodeIds);
    }
    
    int nextUnrouted = 0;
    int nextBends = 0;
    computeRouteMetrics(routes, static_cast<int>(nets->size()), nextUnrouted, nextBends);

    int64_t nextEnergy = (int64_t)config.alpha * nextWireLen + 
                         (int64_t)config.beta * nextOverlap + 
                         (int64_t)config.gamma * nextOOB + 
                         (int64_t)config.epsilon * nextUnrouted + 
                         (int64_t)config.zeta * nextBends + 
                         (int64_t)config.theta * nextPower +
                         (int64_t)config.iota * nextIOLine;

    int64_t deltaE = nextEnergy - state.energy;
    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    
    bool accepted = false;
    if (deltaE <= 0 || prob(localRng) < std::exp(-deltaE / (T * PENALTY_SCALE))) {
        accepted = true;
        state.energy = nextEnergy;
        state.curOverlap = nextOverlap;
        state.curOOB = nextOOB;
        state.curWireLen = nextWireLen;
        state.curUnrouted = nextUnrouted;
        state.curBends = nextBends;
        state.curPowerPenalty = nextPower;
        state.curIOLinePenalty = nextIOLine;
        state.routing = routes; // Store the actual routing results
        state.gridW = hasGrid ? localGrid.width : -1;
        state.gridH = hasGrid ? localGrid.height : -1;
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | ACCEPTED | E: " << nextEnergy 
                  << " | T: " << T);
    } else {
        state.nodes[idxA] = oldNodeA;
        if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
        
        DEBUG_LOG("SA", "Iter " << iterationCount.load() << " | Action: " << actionName 
                  << " | ΔE: " << deltaE << " | REJECTED | T: " << T);
    }
}

void CompactorSA::undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot) {
    if (nodeIdx >= 0 && nodeIdx < (int)currentState.nodes.size()) {
        currentState.nodes[nodeIdx].x = oldX;
        currentState.nodes[nodeIdx].y = oldY;
        currentState.nodes[nodeIdx].rotation = oldRot;
        currentState.nodes[nodeIdx].invalidatePortCache();
    }
}
void CompactorSA::syncPull(ThreadState& local, float& outT) {
    std::shared_lock<std::shared_mutex> lock(stateMutex);
    const bool gridChanged = (local.gridW != currentState.gridW || local.gridH != currentState.gridH);
    // Sync immediately if the active grid changed (e.g., auto-shrink) or global state is better
    if (gridChanged || currentState.energy < local.energy - 1) {
        local.copyFrom(currentState);
        local.portCache.clear();
    }
    // Synchronize temperature
    outT = temperature;
}

void CompactorSA::syncPush(const ThreadState& local, int completedSteps) {
    std::unique_lock<std::shared_mutex> lock(stateMutex);
    
    // Advance global cooling by the exact number of steps this worker completed since its last push
    if (completedSteps > 0) {
        this->temperature *= std::pow(config.coolingRate, static_cast<float>(completedSteps));
    }

    // Always record valid / better states in bestState and bestValidState (matches ST-SA)
    if (local.isValid() || bestState.nodes.empty() || local.energy < bestState.energy) {
        updateBestStatesUnlocked(local);
    }

    // Only update active currentState if local matches the active grid dimensions
    const bool matchesActiveGrid = (!grid || (local.gridW == grid->width && local.gridH == grid->height));
    if (matchesActiveGrid && (local.energy < currentState.energy || (local.isValid() && !currentState.isValid()))) {
        currentState.copyFrom(local);
    }
}

std::vector<RoutedNet> CompactorSA::evaluateRoutesIncremental(const std::vector<FacilityNode>& nodesToRoute,
                                                              const std::vector<int>& changedNodeIds) const {
    if (changedNodeIds.empty()) return evaluateRoutes(nodesToRoute);

    std::unordered_set<int> changed(changedNodeIds.begin(), changedNodeIds.end());
    std::unordered_set<int> affectedNets;
    for (size_t i = 0; i < nets->size(); ++i) {
        const auto& net = (*nets)[i];
        if (changed.count(net.srcId) || changed.count(net.dstId)) {
            affectedNets.insert((int)i);
        }
    }

    std::lock_guard<std::mutex> lock(routeCacheMutex);
    for (int netIdx : affectedNets) {
        routeCache.invalidateNet(netIdx);
    }

    routeBuffer = Router::routeAll(nodesToRoute, *nets, grid->width, grid->height,
                                   static_cast<float>(config.zeta),
                                   config.enableDynamicPorts,
                                   &routeCache);
    return routeBuffer;
}

// --- Delta Calculation Helpers ---
// Stub implementations - will be optimized in separate tasks

CompactorSA::Delta CompactorSA::calcWireLengthDelta(int nodeIdx, const FacilityNode& oldNode) const {
    Delta d;
    if (nodeIdx < 0 || nodeIdx >= (int)currentState.nodes.size()) return d;
    const FacilityNode& newNode = currentState.nodes[nodeIdx];
    for (const auto& netP : mappedNetIndices) {
        if (netP.first != nodeIdx && netP.second != nodeIdx) continue;
        int otherIdx = (netP.first == nodeIdx) ? netP.second : netP.first;
        const auto& other = currentState.nodes[otherIdx];
        int oldDist = std::abs(oldNode.x - other.x) + std::abs(oldNode.y - other.y);
        int newDist = std::abs(newNode.x - other.x) + std::abs(newNode.y - other.y);
        d.wireLen += (newDist - oldDist);
    }
    return d;
}

CompactorSA::Delta CompactorSA::calcPowerPenaltyDelta(int nodeIdx, const FacilityNode& oldNode) const {
    Delta d;
    if (nodeIdx < 0 || nodeIdx >= (int)currentState.nodes.size()) return d;
    const FacilityNode& newNode = currentState.nodes[nodeIdx];
    if (oldNode.typeId == PYLON_ID || newNode.typeId == PYLON_ID) return d;
    const auto* ft = GameData::instance().getFacilityType(newNode.typeId);
    if (!ft || ft->powerConsumption <= 0) return d;

    auto isPowered = [&](const FacilityNode& node) {
        for (const auto& p : currentState.nodes) {
            if (p.typeId != PYLON_ID) continue;
            FacilityNode rangeNode;
            rangeNode.x = p.x - (int)PYLON_RANGE + 1;
            rangeNode.y = p.y - (int)PYLON_RANGE + 1;
            rangeNode.baseW = p.getW() + 2 * ((int)PYLON_RANGE - 1);
            rangeNode.baseH = p.getH() + 2 * ((int)PYLON_RANGE - 1);
            rangeNode.rotation = 0;
            if (node.overlapArea(rangeNode) > 0) return true;
        }
        return false;
    };

    bool wasPowered = isPowered(oldNode);
    bool nowPowered = isPowered(newNode);
    if (wasPowered && !nowPowered) d.power += 1;
    else if (!wasPowered && nowPowered) d.power -= 1;
    return d;
}

#ifdef DEBUG_OUTPUT
bool CompactorSA::LayoutState::validateState(const CompactorSA& optimizer) const {
    // Recalculate all metrics from scratch and compare with tracked state
    int expectedWireLen = optimizer.calcWireLength();
    int expectedOverlap = optimizer.calcOverlapArea();
    int expectedOOB = optimizer.grid ? optimizer.grid->calcOutOfBoundsPenalty(nodes) : 0;
    int expectedPower = optimizer.calcPowerPenalty();
    
    int expectedUnrouted;
    int expectedBends;
    optimizer.recalculateNetMetrics(expectedUnrouted, expectedBends);
    
    // For integer metrics, exact match required (no tolerance needed)
    bool valid = true;
    if (curWireLen != expectedWireLen) {
        valid = false;
    }
    if (curOverlap != expectedOverlap) {
        valid = false;
    }
    if (curOOB != expectedOOB) {
        valid = false;
    }
    if (curPowerPenalty != expectedPower) {
        valid = false;
    }
    if (curUnrouted != expectedUnrouted) {
        valid = false;
    }
    if (curBends != expectedBends) {
        valid = false;
    }
    if (curIOLinePenalty != optimizer.calcIOLinePenalty(nodes)) {
        valid = false;
    }
    
    return valid;
}
#endif
