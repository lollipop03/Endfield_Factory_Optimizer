/**
 * @file Router.h
 * @brief Orthogonal A* conveyor belt router and endpoint-keyed LRU route cache.
 */
#pragma once
#include "core/FacilityNode.h"
#include "core/LogicNet.h"
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <list>
#include <limits>
#include <optional>
#include <string>

/** @brief Classification of a failed net route (telemetry only; not serialized). */
enum class RouteFailReason : uint8_t {
    None = 0,
    Unknown,
    PortsInvalid,
    ExitsBlocked,            ///< Exits exist but are occupied by other routes (turns/same-axis)
    ExitsBlockedByPlacement, ///< No building-free in-bounds exit (neighbor building or OOB)
    MidGridBlocked,
    CappedByBudget
};

/** @brief Stores the result of a single A* orthogonal path. */
struct RoutedNet {
    int netIdx = -1;
    std::vector<Port> path;
    bool success = false;
    int length = 0;
    int bends = 0;
    int intersections = 0;
    int srcPortIdx = -1;
    int dstPortIdx = -1;
    TransportKind transport = TransportKind::Conveyor;
    RouteFailReason failReason = RouteFailReason::None; ///< Telemetry only; omitted from layout JSON.
};

/** @brief Cache key for route results based on net and endpoint configurations. */
struct RouteCacheKey {
    int netIdx;
    int srcX, srcY, srcRot;
    int dstX, dstY, dstRot;
    int srcPortIdx;
    int dstPortIdx;
    int gridW;
    int gridH;
    uint8_t transport = 0;
    int bendWeightFixed = 1000; ///< bendWeight * 100 rounded to int

    bool operator==(const RouteCacheKey& other) const {
        return netIdx == other.netIdx &&
               srcX == other.srcX && srcY == other.srcY && srcRot == other.srcRot &&
               dstX == other.dstX && dstY == other.dstY && dstRot == other.dstRot &&
               srcPortIdx == other.srcPortIdx && dstPortIdx == other.dstPortIdx &&
               gridW == other.gridW && gridH == other.gridH &&
               transport == other.transport &&
               bendWeightFixed == other.bendWeightFixed;
    }
};

namespace std {
    template<>
    struct hash<RouteCacheKey> {
        size_t operator()(const RouteCacheKey& k) const {
            size_t h = std::hash<int>{}(k.netIdx);
            auto mix = [&h](size_t v) {
                h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            };
            mix(std::hash<int>{}(k.srcX));
            mix(std::hash<int>{}(k.srcY));
            mix(std::hash<int>{}(k.srcRot));
            mix(std::hash<int>{}(k.dstX));
            mix(std::hash<int>{}(k.dstY));
            mix(std::hash<int>{}(k.dstRot));
            mix(std::hash<int>{}(k.srcPortIdx));
            mix(std::hash<int>{}(k.dstPortIdx));
            mix(std::hash<int>{}(k.gridW));
            mix(std::hash<int>{}(k.gridH));
            mix(std::hash<uint8_t>{}(k.transport));
            mix(std::hash<int>{}(k.bendWeightFixed));
            return h;
        }
    };
}

/** @brief LRU cache for route results to avoid redundant A* searches. */
class RouteCache {
private:
    std::unordered_map<RouteCacheKey, RoutedNet> cache_;
    std::list<RouteCacheKey> lruList_;
    std::unordered_map<RouteCacheKey, std::list<RouteCacheKey>::iterator> lruMap_;
    std::unordered_map<int, std::unordered_set<RouteCacheKey>> keysByNet_;
    size_t maxSize_;

    size_t hits_ = 0;
    size_t misses_ = 0;

public:
    explicit RouteCache(size_t maxSize = 10000) : maxSize_(maxSize) {}

    /** @brief Attempts to retrieve a cached route result. */
    std::optional<RoutedNet> get(const RouteCacheKey& key) {
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            hits_++;
            // O(1) move to front of LRU list without reallocating list node
            auto itLru = lruMap_.find(key);
            if (itLru != lruMap_.end()) {
                lruList_.splice(lruList_.begin(), lruList_, itLru->second);
            }
            return it->second;
        }
        misses_++;
        return std::nullopt;
    }

    /** @brief Stores a route result in the cache with LRU eviction. */
    void put(const RouteCacheKey& key, const RoutedNet& result) {
        if (maxSize_ == 0) return;
        // If key exists, update and move to front
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            it->second = result;
            auto itLru = lruMap_.find(key);
            if (itLru != lruMap_.end()) {
                lruList_.splice(lruList_.begin(), lruList_, itLru->second);
            }
            return;
        }

        // Evict LRU if at capacity
        if (cache_.size() >= maxSize_) {
            const auto lruKey = lruList_.back();
            lruList_.pop_back();
            lruMap_.erase(lruKey);
            cache_.erase(lruKey);
            auto itNet = keysByNet_.find(lruKey.netIdx);
            if (itNet != keysByNet_.end()) {
                itNet->second.erase(lruKey);
                if (itNet->second.empty()) {
                    keysByNet_.erase(itNet);
                }
            }
        }

        // Insert new entry
        cache_[key] = result;
        lruList_.push_front(key);
        lruMap_[key] = lruList_.begin();
        keysByNet_[key.netIdx].insert(key);
    }

    /** @brief Invalidates all cached routes for a specific net in O(entries for net). */
    void invalidateNet(int netIdx) {
        auto itNet = keysByNet_.find(netIdx);
        if (itNet == keysByNet_.end()) return;
        for (const auto& key : itNet->second) {
            auto itLru = lruMap_.find(key);
            if (itLru != lruMap_.end()) {
                lruList_.erase(itLru->second);
                lruMap_.erase(itLru);
            }
            cache_.erase(key);
        }
        keysByNet_.erase(itNet);
    }

    /** @brief Clears all cached routes. */
    void clear() {
        cache_.clear();
        lruList_.clear();
        lruMap_.clear();
        keysByNet_.clear();
        hits_ = 0;
        misses_ = 0;
    }

    /** @brief Returns current cache size. */
    [[nodiscard]] size_t size() const noexcept { return cache_.size(); }

    /** @brief Returns cache hit count. */
    [[nodiscard]] size_t getHits() const noexcept { return hits_; }

    /** @brief Returns cache miss count. */
    [[nodiscard]] size_t getMisses() const noexcept { return misses_; }

    /** @brief Returns cache hit rate (0.0 to 1.0). */
    [[nodiscard]] double getHitRate() const noexcept {
        size_t total = hits_ + misses_;
        return total > 0 ? static_cast<double>(hits_) / total : 0.0;
    }
};

/** @brief Per-cell occupancy flags for dual-layer belt and pipe routing.
 *  Pure physical occupancy state (intentionally decoupled from future converger/splitter flow topology). */
struct CellState {
    uint16_t flags = 0;
    static constexpr uint16_t BELT_BUILDING = 1u << 0;
    static constexpr uint16_t PIPE_BUILDING = 1u << 1;
    static constexpr uint16_t HORZ_BELT     = 1u << 2;
    static constexpr uint16_t VERT_BELT     = 1u << 3;
    static constexpr uint16_t TURN_BELT     = 1u << 4;
    static constexpr uint16_t HORZ_PIPE     = 1u << 5;
    static constexpr uint16_t VERT_PIPE     = 1u << 6;
    static constexpr uint16_t TURN_PIPE     = 1u << 7;

    bool hasBuilding(TransportKind kind) const noexcept {
        return (flags & (kind == TransportKind::Pipe ? PIPE_BUILDING : BELT_BUILDING)) != 0;
    }
    bool hasHorz(TransportKind kind) const noexcept {
        return (flags & (kind == TransportKind::Pipe ? HORZ_PIPE : HORZ_BELT)) != 0;
    }
    bool hasVert(TransportKind kind) const noexcept {
        return (flags & (kind == TransportKind::Pipe ? VERT_PIPE : VERT_BELT)) != 0;
    }
    bool hasTurn(TransportKind kind) const noexcept {
        return (flags & (kind == TransportKind::Pipe ? TURN_PIPE : TURN_BELT)) != 0;
    }
    void setBeltBuilding() noexcept { flags |= BELT_BUILDING; }
    void setPipeBuilding() noexcept { flags |= PIPE_BUILDING; }
    void setHorz(TransportKind kind) noexcept { flags |= (kind == TransportKind::Pipe ? HORZ_PIPE : HORZ_BELT); }
    void setVert(TransportKind kind) noexcept { flags |= (kind == TransportKind::Pipe ? VERT_PIPE : VERT_BELT); }
    void setTurn(TransportKind kind) noexcept { flags |= (kind == TransportKind::Pipe ? TURN_PIPE : TURN_BELT); }
};

/** @brief Open-set priority queue node for 4-direction orthogonal A*. */
struct AStarOpenNode {
    int x = 0;
    int y = 0;
    int dir = 0; // 0=East(+1,0), 1=West(-1,0), 2=South(0,+1), 3=North(0,-1)
    float g = 0.0f;
    float f = 0.0f;
};

/** @brief Thread-local reusable workspace eliminating per-search heap allocations in A*. */
struct RouterWorkspace {
    /// Width of the per-cell goal mask and per-node used-port masks.
    /// Port indices at or beyond this are not representable: they cannot be reserved
    /// one-to-one nor item-bound, so routing must refuse them rather than skip the
    /// checks. Largest facility in `data/facilities.json` has 20 ports; cluster
    /// aggregation must stay below this limit (asserted by `check:data`).
    static constexpr size_t kMaxPortMaskBits = 32;
    int allocatedW = 0;
    int allocatedH = 0;
    uint32_t searchGen = 0;
    uint32_t goalGen = 0;

    std::vector<uint32_t> visitGen;     ///< Generation stamp per (x,y,dir) state
    std::vector<float> costSoFar;       ///< Best g-cost per state for current searchGen
    std::vector<int32_t> costSoFarInt;  ///< Best integer g-cost per state for Dial's bucket A*
    std::vector<int> parentState;       ///< Predecessor state (>=0) or root sentinel (<-1)
    std::vector<CellState> gridMap;     ///< Reusable per-cell occupancy grid
    std::vector<uint32_t> goalStamp;    ///< Generation stamp for O(1) multi-target cell lookup
    std::vector<uint32_t> goalMask;     ///< Bitmask of target port indices (< kMaxPortMaskBits) at each goal cell
    std::vector<AStarOpenNode> openHeap;
    std::vector<std::vector<std::pair<int32_t, int32_t>>> fBuckets; ///< Circular f-bucket ring for integer A*
    std::vector<int> netOrder;
    std::vector<int> idToNodeIdx;       ///< Dense lookup for node IDs in [0, 4096)
    std::vector<uint32_t> usedOutMask;  ///< Per-node bitmask for output ports [0, kMaxPortMaskBits)
    std::vector<uint32_t> usedInMask;   ///< Per-node bitmask for input ports [0, kMaxPortMaskBits)

    uint64_t lastExpandedNodes = 0;     ///< Telemetry: A* states expanded in last routeAll call

    void ensureCapacity(int gridW, int gridH) {
        if (gridW <= 0 || gridH <= 0) return;
        const size_t cells = static_cast<size_t>(gridW) * static_cast<size_t>(gridH);
        const size_t states = cells * 4;
        if (allocatedW != gridW || allocatedH != gridH || visitGen.size() < states) {
            allocatedW = gridW;
            allocatedH = gridH;
            visitGen.assign(states, 0);
            costSoFar.resize(states);
            costSoFarInt.resize(states);
            parentState.resize(states);
            gridMap.resize(cells);
            goalStamp.assign(cells, 0);
            goalMask.resize(cells);
            searchGen = 0;
            goalGen = 0;
        }
    }

    uint32_t nextSearchGen() {
        if (++searchGen == 0) {
            std::fill(visitGen.begin(), visitGen.end(), 0);
            searchGen = 1;
        }
        return searchGen;
    }

    uint32_t nextGoalGen() {
        if (++goalGen == 0) {
            std::fill(goalStamp.begin(), goalStamp.end(), 0);
            goalGen = 1;
        }
        return goalGen;
    }
};

/** @brief Physical-validity verification result for a routed layout. */
struct RouteVerificationResult {
    bool valid = true;
    std::string error;
    int verifiedSuccessCount = 0;
    int verifiedBends = 0;
    int verifiedIntersections = 0;
};

/** @brief Port candidate search strategy for Router::routeAll. */
enum class PortSearchMode : uint8_t {
    PairwiseBounded = 0,     ///< Bounded top-K port pair loop (default K=12)
    PairwiseAdaptiveExpand,  ///< Try top-K first; expand remaining pairs only on failure
    MultiSourceTarget        ///< Single unified Multi-Source / Multi-Target A* search
};

/** @brief Net routing order strategy for Router::routeAll. */
enum class NetOrderingMode : uint8_t {
    ShortestFirst = 0,       ///< Shortest center-to-center Manhattan distance first
    ConstrainedFirst,        ///< Static constrained-first proxy (fewer ports, pipe priority, distance)
    AdaptiveFailFirst        ///< Promote failed nets to front and retry up to maxFailFirstRetries
};

/** @brief Configuration options controlling Router search & ordering behavior. */
struct RouterOptions {
    float bendWeight = 10.0f;
    bool enableDynamicPorts = true;
    PortSearchMode portSearchMode = PortSearchMode::MultiSourceTarget;
    NetOrderingMode netOrderingMode = NetOrderingMode::ShortestFirst;
    size_t maxPairwiseAttempts = 12;
    int maxFailFirstRetries = 1;
    bool enableAdaptiveExpansion = false;        ///< Opt-in Phase 1->2 search-effort escalation on capped failures
    uint32_t adaptivePhase1MaxExpansions = 0;    ///< 0 = existing online EWMA cap when allowOnlineCap
    uint32_t adaptivePhase2MaxExpansions = 1024; ///< 0 = uncapped; forced above phase 1 when > 0
    bool incrementalPortScarcity = false;        ///< Opt-in: order affected incremental nets by open exits
};

/** @brief Per-cell owner tracking for O(1) incremental route uncommit & crossing accounting. */
struct CellNetOwners {
    int beltHorz = -1;
    int beltVert = -1;
    int pipeHorz = -1;
    int pipeVert = -1;
    uint8_t beltCrossOwner = 0; ///< 0 = credit on beltHorz, 1 = credit on beltVert
    uint8_t pipeCrossOwner = 0; ///< 0 = credit on pipeHorz, 1 = credit on pipeVert
};

/** @brief Summary returned by IncrementalRoutingState::evaluateMove(). */
struct IncrementalMoveResult {
    int unrouted = 0;
    int bends = 0;
    int affectedNetCount = 0;
    bool usedFullFallback = false;
};

/**
 * @brief Stateful 3-stage dependency-based incremental router for Simulated Annealing workers.
 *
 * Maintains physically exact building refcounts, dual-layer belt/pipe occupancy,
 * per-cell route owners, and an undo log so rejected SA moves roll back in O(affected cells)
 * without copying the full routing vector or re-running A*.
 */
class IncrementalRoutingState {
public:
    void reset() noexcept { initialized_ = false; }

    [[nodiscard]] bool matchesConfig(int gridW, int gridH,
                                     size_t nodeCount, size_t netCount,
                                     const RouterOptions& opts) const noexcept {
        return initialized_ &&
               gridW_ == gridW && gridH_ == gridH &&
               nodeCount_ == nodeCount && netCount_ == netCount &&
               options_.bendWeight == opts.bendWeight &&
               options_.enableDynamicPorts == opts.enableDynamicPorts &&
               options_.portSearchMode == opts.portSearchMode &&
               options_.netOrderingMode == opts.netOrderingMode &&
               options_.maxPairwiseAttempts == opts.maxPairwiseAttempts &&
               options_.maxFailFirstRetries == opts.maxFailFirstRetries &&
               options_.enableAdaptiveExpansion == opts.enableAdaptiveExpansion &&
               options_.adaptivePhase1MaxExpansions == opts.adaptivePhase1MaxExpansions &&
               options_.adaptivePhase2MaxExpansions == opts.adaptivePhase2MaxExpansions &&
               options_.incrementalPortScarcity == opts.incrementalPortScarcity;
    }

    [[nodiscard]] bool matchesConfig(int gridW, int gridH,
                                     size_t nodeCount, size_t netCount,
                                     float bendWeight, bool enableDynamicPorts) const noexcept {
        return initialized_ &&
               gridW_ == gridW && gridH_ == gridH &&
               nodeCount_ == nodeCount && netCount_ == netCount &&
               options_.bendWeight == bendWeight &&
               options_.enableDynamicPorts == enableDynamicPorts;
    }

    /** @brief Initializes incremental state directly from an existing physically valid route set (0 A* calls). */
    void syncFromRoutes(const std::vector<FacilityNode>& nodes,
                        const std::vector<LogicNet>& nets,
                        const std::vector<RoutedNet>& existingRoutes,
                        int gridW, int gridH,
                        const RouterOptions& options);

    /** @brief Initializes incremental state by moving route paths out of `existingRoutes`. */
    void syncFromRoutesMove(const std::vector<FacilityNode>& nodes,
                            const std::vector<LogicNet>& nets,
                            std::vector<RoutedNet>&& existingRoutes,
                            int gridW, int gridH,
                            const RouterOptions& options);

    /** @brief Full rebuild via Router::routeAll followed by grid/owner sync. */
    void rebuildFull(const std::vector<FacilityNode>& nodes,
                     const std::vector<LogicNet>& nets,
                     int gridW, int gridH,
                     const RouterOptions& options,
                     RouterWorkspace& workspace);

    /**
     * @brief Evaluates moving/rotating/swapping 1..K nodes incrementally.
     *        Caller MUST follow with either commitPendingMove() or rollbackPendingMove().
     */
    [[nodiscard]] IncrementalMoveResult evaluateMove(const std::vector<FacilityNode>& nodes,
                                                     const std::vector<LogicNet>& nets,
                                                     const int* changedNodeIndices,
                                                     const FacilityNode* oldNodes,
                                                     int changedCount,
                                                     bool allowFullFallbackIfBlocked,
                                                     RouterWorkspace& workspace,
                                                     int64_t maxAcceptableRoutingEnergy = std::numeric_limits<int64_t>::max(),
                                                     int unroutedPenaltyWeight = 0,
                                                     int bendPenaltyWeight = 0,
                                                     bool allowOnlineAStarCap = false);

    /**
     * @brief Evaluates reassigning or swapping endpoints on 1..K nets incrementally (no building movement).
     *        `nets` must already contain the updated endpoints.
     *        Caller MUST follow with either commitPendingMove() or rollbackPendingMove().
     */
    [[nodiscard]] IncrementalMoveResult evaluateNetEndpointMove(const std::vector<FacilityNode>& nodes,
                                                                const std::vector<LogicNet>& nets,
                                                                const int* changedNetIndices,
                                                                int changedCount,
                                                                bool allowFullFallbackIfBlocked,
                                                                RouterWorkspace& workspace,
                                                                int64_t maxAcceptableRoutingEnergy = std::numeric_limits<int64_t>::max(),
                                                                int unroutedPenaltyWeight = 0,
                                                                int bendPenaltyWeight = 0,
                                                                bool allowOnlineAStarCap = false);

    void commitPendingMove();
    void rollbackPendingMove(const std::vector<FacilityNode>& restoredNodes,
                             const std::vector<LogicNet>& nets);

    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }
    [[nodiscard]] const std::vector<RoutedNet>& routes() const noexcept { return routes_; }
    [[nodiscard]] int unroutedCount() const noexcept { return unroutedCount_; }
    [[nodiscard]] size_t failedNetCount() const noexcept { return failedNets_.size(); }
    [[nodiscard]] int totalBends() const noexcept { return totalBends_; }
    [[nodiscard]] uint64_t totalIncrementalSteps() const noexcept { return totalIncrementalSteps_; }
    [[nodiscard]] uint64_t totalAffectedNetsRerouted() const noexcept { return totalAffectedNetsRerouted_; }
    [[nodiscard]] uint64_t totalFullFallbacks() const noexcept { return totalFullFallbacks_; }
    [[nodiscard]] uint64_t totalFullFallbackAttempts() const noexcept { return totalFullFallbackAttempts_; }
    [[nodiscard]] uint64_t totalFullFallbackRejections() const noexcept { return totalFullFallbackRejections_; }

private:
    struct NetMeta {
        using FailKind = RouteFailReason;
        int minX = 0, minY = 0, maxX = -1, maxY = -1;
        bool isDetoured = false;
        RouteFailReason failKind = RouteFailReason::None;
        int failMinX = 0, failMinY = 0, failMaxX = -1, failMaxY = -1;
    };
    struct SavedNetRecord {
        int netIdx = -1;
        RoutedNet route;
        NetMeta meta;
    };
    struct PendingNodeChange {
        int nodeIdx = -1;
        FacilityNode oldNode;
        FacilityNode newNode;
    };
    struct PendingNetChange {
        int netIdx = -1;
        int oldSrcIdx = -1;
        int oldDstIdx = -1;
        int newSrcIdx = -1;
        int newDstIdx = -1;
    };

    [[nodiscard]] int findNodeIdx(int nodeId) const noexcept;
    void refreshNodePortItems(int nodeIdx, const std::vector<LogicNet>& nets);
    void removeNetFromNodeList(int nodeIdx, int netIdx);
    void addNetToNodeList(int nodeIdx, int netIdx);
    void initTopology(const std::vector<FacilityNode>& nodes,
                      const std::vector<LogicNet>& nets,
                      int gridW, int gridH,
                      const RouterOptions& options);
    void applyBuildingDelta(const FacilityNode& node, int delta,
                            std::vector<int>* outVacatedCells,
                            std::vector<int>* outNewlyBlockedCells);
    void commitRouteToGrid(int netIdx);
    void uncommitRouteFromGrid(int netIdx);
    void markFailedNet(int netIdx) noexcept;
    void unmarkFailedNet(int netIdx) noexcept;
    void finalizeSyncedRoutes(const std::vector<LogicNet>& nets);
    bool routeSingleNet(int netIdx,
                        const std::vector<FacilityNode>& nodes,
                        const std::vector<LogicNet>& nets,
                        RouterWorkspace& workspace,
                        bool* outBlockedByRouteOnly = nullptr,
                        bool allowOnlineCap = false);
    void sortAffectedNetsForRouting(const std::vector<FacilityNode>& nodes,
                                    const std::vector<LogicNet>& nets);

    struct ScratchActivePort {
        Port port;
        int portIdx = -1;
        int exitX = 0;
        int exitY = 0;
        int dir = 0;
        bool preferred = false;
    };

    bool initialized_ = false;
    int gridW_ = 0;
    int gridH_ = 0;
    size_t nodeCount_ = 0;
    size_t netCount_ = 0;
    RouterOptions options_;

    std::vector<int> idToNodeIdx_;
    std::unordered_map<int, int> fallbackIdToIdx_;
    bool hasFallbackIds_ = false;
    std::vector<std::pair<int, int>> netNodeIndices_; ///< netIdx -> (srcNodeIdx, dstNodeIdx)
    std::vector<std::vector<int>> nodeIdxToNets_;
    std::vector<std::string> srcPortItems_;           ///< flat [nodeIdx * 32 + portIdx] or empty
    std::vector<std::string> dstPortItems_;

    std::vector<uint16_t> buildingBeltCount_;
    std::vector<uint16_t> buildingPipeCount_;
    std::vector<CellState> gridMap_;
    std::vector<CellNetOwners> owners_;
    std::vector<uint32_t> usedOutMask_;
    std::vector<uint32_t> usedInMask_;
    std::vector<RoutedNet> routes_;
    std::vector<NetMeta> netMeta_;

    int unroutedCount_ = 0;
    int totalBends_ = 0;
    std::vector<int> failedNets_;
    std::vector<int> failedNetPos_;

    // Generation-stamped scratch & undo log (reused across moves without allocations)
    uint32_t affectedGen_ = 0;
    std::vector<uint32_t> netAffectedStamp_;
    std::vector<uint32_t> nodeTouchedStamp_;
    std::vector<int> affectedNets_;
    std::vector<NetMeta> uncommittedBBoxes_;
    std::vector<int> vacatedCells_;
    std::vector<int> newlyBlockedCells_;
    std::vector<SavedNetRecord> undoSavedNets_;
    std::vector<PendingNodeChange> pendingNodes_;
    std::vector<PendingNetChange> pendingNetChanges_;
    std::vector<int> touchedPortItemNodes_;
    bool pendingActive_ = false;
    bool pendingUsedFullFallback_ = false;
    std::vector<RoutedNet> fallbackBackupRoutes_;
    std::vector<ScratchActivePort> scratchValidSrcs_;
    std::vector<ScratchActivePort> scratchValidDsts_;
    std::vector<ScratchActivePort> scratchRoutableSrcs_;
    std::vector<ScratchActivePort> scratchRoutableDsts_;

    double onlineSuccessExpEwma_ = 96.0;
    double onlineSuccessRatioEwma_ = 4.0;
    uint64_t totalIncrementalSteps_ = 0;
    uint64_t totalAffectedNetsRerouted_ = 0;
    uint64_t totalFullFallbacks_ = 0;
    uint64_t totalFullFallbackAttempts_ = 0;
    uint64_t totalFullFallbackRejections_ = 0;
};

/** @brief Global A* pathfinder for orthogonal conveyor belt routing. */
class Router {
public:
    /**
     * @brief Routes all connections in the layout with explicit RouterOptions.
     */
    [[nodiscard]] static std::vector<RoutedNet> routeAll(const std::vector<FacilityNode>& nodes,
                                           const std::vector<LogicNet>& nets,
                                           int gridW, int gridH,
                                           const RouterOptions& options,
                                           RouteCache* cache = nullptr,
                                           RouterWorkspace* workspace = nullptr);

    /**
     * @brief Routes all connections in the layout, avoiding buildings
     * @param nodes Vector of facility nodes to route between
     * @param nets Logic nets defining source-destination connections
     * @param gridW Grid width in cells
     * @param gridH Grid height in cells
     * @param bendWeight Penalty weight for path bends (default: 10.0)
     * @param enableDynamicPorts Allow dynamic port selection optimization (default: true)
     * @param cache Optional route cache for performance (default: nullptr)
     * @param workspace Optional reusable A* workspace to avoid repeated heap allocations
     * @return Vector of routed nets with success status and path details
     */
    [[nodiscard]] static std::vector<RoutedNet> routeAll(const std::vector<FacilityNode>& nodes, 
                                           const std::vector<LogicNet>& nets, 
                                           int gridW, int gridH,
                                           float bendWeight = 10.0f,
                                           bool enableDynamicPorts = true,
                                           RouteCache* cache = nullptr,
                                           RouterWorkspace* workspace = nullptr);

    /**
     * @brief Verifies physical validity and metric consistency of a routed net set.
     */
    [[nodiscard]] static RouteVerificationResult verifyRouting(
        const std::vector<FacilityNode>& nodes,
        const std::vector<LogicNet>& nets,
        const std::vector<RoutedNet>& routes,
        int gridW, int gridH,
        bool enableDynamicPorts = true);
};
