/**
 * @file CompactorSA.h
 * @brief Simulated Annealing core optimization engine and layout state definitions.
 */
#pragma once
#include "core/FacilityNode.h"
#include "core/LogicNet.h"
#include "core/IOLineConfig.h"
#include "optimizer/FixedOutlineGrid.h"
#include "optimizer/Router.h"
#include <vector>
#include <random>
#include <cmath>
#include <mutex>
#include <shared_mutex>
#include <atomic>
#include <map>
#include <limits>

constexpr int PENALTY_SCALE = 1000;

/**
 * @struct PortPairCache
 * @brief Caches best port pair selections for each net to avoid O(P²) recalculation.
 *
 * Maps netIdx -> (srcPortIdx, dstPortIdx) for fast lookup.
 * Entries are invalidated when source or destination nodes move.
 */
struct PortPairCache {
    std::map<int, std::pair<int, int>> bestPairs; // netIdx -> (srcPortIdx, dstPortIdx)
    void clear() { bestPairs.clear(); }
    void invalidateNet(int netIdx) { bestPairs.erase(netIdx); }
};

/**
 * @class CompactorSA
 * @brief Simulated Annealing core optimization engine for factory compaction.
 *
 * MT-SA strategy adapted from:
 * Vales et al., "A parallel optimization approach for controlling allele diversity in conservation schemes,"
 * Mathematical Biosciences, Vol. 183, Issue 2, June 2003, pp. 161-173.
 */
class CompactorSA {
public:
    enum class PortExitGuardMode : uint8_t {
        Off = 0,
        Reject,
        Retry
    };

    struct SAConfig {
        // Temperature parameters (float, used in SA acceptance formula)
        float initialTemp = 5.0f;
        float coolingRate = 0.9995f;
        float minTemperature = 0.001f;

        int alpha = 1;      // wire length weight
        int beta = 100;     // overlap penalty weight
        int gamma = 500;    // out-of-bounds penalty weight
        int epsilon = 500;  // unrouted net penalty weight
        int zeta = 10;      // bend count penalty weight
        int theta = 100;    // power supply penalty weight
        int iota = 200;     // IO line attachment penalty weight

        // Feature flags
        bool enableDynamicPorts = true;      // allow routing port swaps
        bool useSimplifiedWireLength = true; // Use simplified (origin-to-origin) wire length during SA
        PortExitGuardMode portExitGuardMode = PortExitGuardMode::Off; // opt-in pre-routing placement guard
        bool enableExitAwareProposals = false; // Opt-in pre-routing exit-aware MOVE/ROTATE proposal bias
    };

    struct ParetoPoint {
        int gridW = 0;
        int gridH = 0;
        int area = 0;
        int routedLength = 0;
        int bends = 0;
        int64_t energy = 0;
    };

    struct LayoutState {
        std::vector<FacilityNode> nodes;
        std::vector<LogicNet> nets;      // Per-state net topology (tracks Depot IO pool reassignments)
        std::vector<RoutedNet> routing;  // INVARIANT: routing.size() == nets.size(), indices must match
        int64_t energy = std::numeric_limits<int64_t>::max();
        int curWireLen = std::numeric_limits<int>::max();
        int curOverlap = std::numeric_limits<int>::max();
        int curOOB = std::numeric_limits<int>::max();
        int curPowerPenalty = std::numeric_limits<int>::max();
        int curUnrouted = std::numeric_limits<int>::max();
        int curBends = std::numeric_limits<int>::max();
        int curIOLinePenalty = std::numeric_limits<int>::max();

        int gridW = -1;
        int gridH = -1;

        /** @brief Returns true if hard placement/routing/power constraints are satisfied. */
        [[nodiscard]] bool isValid() const noexcept {
            return curOverlap == 0 && curOOB == 0 && curUnrouted == 0 && curPowerPenalty == 0 && curIOLinePenalty == 0;
        }

        void clear() {
            nodes.clear();
            nets.clear();
            routing.clear();
            energy = std::numeric_limits<int64_t>::max();
        }

        void copyFrom(const LayoutState& other) {
            nodes = other.nodes;
            nets = other.nets;
            routing = other.routing;
            energy = other.energy;
            curWireLen = other.curWireLen;
            curOverlap = other.curOverlap;
            curOOB = other.curOOB;
            curPowerPenalty = other.curPowerPenalty;
            curUnrouted = other.curUnrouted;
            curBends = other.curBends;
            curIOLinePenalty = other.curIOLinePenalty;

            gridW = other.gridW;
            gridH = other.gridH;
        }

        /** @brief Validates that tracked state matches exact recalculated metrics and routing invariants. */
        [[nodiscard]] bool validateState(const CompactorSA& optimizer) const;
    };

    /** @brief Thread-local state for parallel SA worker threads. */
    struct ThreadState : public LayoutState {
        PortPairCache portCache;             // Thread-local port cache to avoid data races
        RouterWorkspace routerWorkspace;     // Thread-local reusable A* workspace
        IncrementalRoutingState incRouter;   // Thread-local 3-stage incremental SA router

        // Thread-local net topology tables mirroring this->nets (race-free under MT-SA Depot IO moves)
        std::vector<std::pair<int, int>> mappedNetIndices;
        std::vector<TransportKind> mappedNetTransports;
        std::vector<std::vector<int>> nodeIdxToNets;
        std::vector<int> depotOutUsed;
        std::vector<int> depotInUsed;
        bool topologyCacheValid = false;

        void copyFrom(const LayoutState& other) {
            bool sameTopology = topologyCacheValid &&
                                nodes.size() == other.nodes.size() &&
                                nets.size() == other.nets.size();
            if (sameTopology) {
                for (size_t i = 0; i < nodes.size(); ++i) {
                    if (nodes[i].id != other.nodes[i].id) {
                        sameTopology = false;
                        break;
                    }
                }
            }
            if (sameTopology) {
                for (size_t i = 0; i < nets.size(); ++i) {
                    if (nets[i].srcId != other.nets[i].srcId ||
                        nets[i].dstId != other.nets[i].dstId ||
                        nets[i].transport != other.nets[i].transport) {
                        sameTopology = false;
                        break;
                    }
                }
            }
            LayoutState::copyFrom(other);
            incRouter.reset();
            topologyCacheValid = sameTopology;
            // Don't copy portCache or routerWorkspace - each thread maintains its own
        }
    };

    /** @brief Thread-safe POD snapshot of optimizer metrics for UI/CLI progress display. */
    struct StatsSnapshot {
        float temperature = 0.0f;
        int64_t energy = std::numeric_limits<int64_t>::max();
        int64_t bestEnergy = std::numeric_limits<int64_t>::max();
        bool hasBest = false;
        bool hasBestValid = false;
        int bestValidGridW = -1;
        int bestValidGridH = -1;
        int gridW = -1;
        int gridH = -1;
        bool isValid = false;
        int wireLen = 0;
        int overlap = 0;
        int oob = 0;
        int unrouted = 0;
        int bends = 0;
        int powerPenalty = 0;
        int ioLinePenalty = 0;
    };

    SAConfig config;
    float temperature = config.initialTemp;

    std::atomic<bool> isRunning{false};
    std::atomic<int> iterationCount{0};

    LayoutState currentState;
    LayoutState bestState;
    LayoutState bestValidState;
    std::vector<FacilityNode> snapshotState;

    const std::vector<LogicNet>* nets = nullptr;
    FixedOutlineGrid* grid = nullptr;
    const IOLineConfig* ioLineConfig = nullptr;

    CompactorSA() : rng_(std::random_device{}()) {}

    /** @brief Seeds the ST-SA random generator (0 = default; use seedRng for reproducibility). */
    void seedRng(uint32_t seed) { rng_.seed(seed); }

    /** @brief Initializes the optimizer with layout and constraints. */
    void init(const std::vector<FacilityNode>& nodes,
              const std::vector<LogicNet>& nets,
              FixedOutlineGrid& grid,
              const IOLineConfig* ioCfg = nullptr);

    /** @brief Thread-safe read of current node positions for display/GUI. */
    void getLatestNodes(std::vector<FacilityNode>& outNodes) const;
    /** @brief Thread-safe atomic read of nodes, routing, and optional net topology for consistent display. */
    void getLatestState(std::vector<FacilityNode>& outNodes,
                        std::vector<RoutedNet>& outRouting,
                        std::vector<LogicNet>* outNets = nullptr) const;
    /** @brief Thread-safe snapshot of scalar stats and grid dimensions. */
    [[nodiscard]] StatsSnapshot getStatsSnapshot() const;
    /** @brief Thread-safe initialization of state/snapshot/best before MT-SA workers start. */
    void prepareParallelRun();

    void start();
    void stop();
    void stopAndRestoreBest();
    void reset();
    /** @brief Restores the last manual snapshot. */
    void restoreSnapshot();

    /** @brief Checks if a valid bestValidState exists. */
    [[nodiscard]] bool hasBestValidState() const;
    /** @brief Returns bounded non-dominated (area, routedLength) valid solutions seen during optimization. */
    [[nodiscard]] std::vector<ParetoPoint> getParetoFrontier() const;
    /** @brief Records currentState into the Pareto frontier if valid (thread-safe). */
    void recordCurrentValidParetoPoint();

    /** @brief Synchronizes the internal state with external nodes, routing, and optional updated nets. */
    void syncState(const std::vector<FacilityNode>& externalNodes,
                   const std::vector<RoutedNet>& routedNets = {},
                   const std::vector<LogicNet>* externalNets = nullptr);
    /** @brief Rebuilds internal node-index to net lookup tables after node count or ID changes. */
    void rebuildNetIndices();
    /** @brief Sets the snapshot captured for Undo on the next start()/prepareParallelRun() call. */
    void setPendingSnapshot(const std::vector<FacilityNode>& snap,
                            const std::vector<LogicNet>* snapNets = nullptr);
    /** @brief Updates grid dimensions under optimizer state lock (safe with MT-SA readers). */
    void setGridDimensionsThreadSafe(int width, int height, bool reheatIfValid = false);
    /** @brief Atomically attempts a single safe auto-shrink step under optimizer state lock. */
    bool tryAutoShrinkStepLocked(int minGridSize = 5, int alternationPeriod = 200);
    /**
     * @brief Attempts a fast, lock-free-evaluated in-progress LP compaction step on valid states.
     * @param allowShrinkGrid If true, tightens grid bounds to the compacted valid placement.
     * @param minGridSize Minimum allowed width/height when shrinking.
     * @param cooldownIterations Minimum SA iterations between LP probes.
     * @return true if a strictly better valid layout was committed.
     */
    bool tryLPCompactionStep(bool allowShrinkGrid, int minGridSize = 5, int cooldownIterations = 200);

    /** @brief Executes a fixed number of cooling steps. */
    void runBatch(int stepsPerFrame);

    // --- MT-SA Bridge Methods (Thread-Safe) ---
    /** @brief Synchronizes local worker state with global best if global is better. */
    void syncPull(ThreadState& local, float& outT);
    /** @brief Pushes a local state to global state and advances global cooling by completedSteps. */
    void syncPush(const ThreadState& local, int completedSteps);

    /**
     * @brief Internal core perturbation logic used by single-threaded and parallel optimizers.
     * @param state Working thread-local layout state modified on accepted moves.
     * @param T Current annealing temperature.
     * @param localRng Per-thread random generator.
     * @param routeCacheOverride Optional cache for MT workers. If null, shared SA route cache is used.
     * @return true if the perturbation was accepted, false if rejected or skipped.
     */
    bool perturbLocal(ThreadState& state, float T, std::mt19937& localRng,
                      RouteCache* routeCacheOverride = nullptr,
                      bool syncRoutingOut = true,
                      int portExitGuardRetry = 0);

    [[nodiscard]] uint64_t portExitGuardRejections() const noexcept {
        return portExitGuardRejections_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] uint64_t portExitGuardRetriesUsed() const noexcept {
        return portExitGuardRetriesUsed_.load(std::memory_order_relaxed);
    }
    [[nodiscard]] uint64_t autoShrinkProbes() const noexcept {
        return autoShrinkProbes_.load(std::memory_order_relaxed);
    }

    // --- Energy Components ---
    /** @brief Recomputes all energy components fully and refreshes tracked state. */
    void refreshState();
    /** @return Active net vector associated with a LayoutState (falls back to currentState/initial nets if empty). */
    [[nodiscard]] const std::vector<LogicNet>& activeNetsFor(const LayoutState& state) const noexcept;
    /** @return Total estimated wirelength across all nets (with port matching and caching). */
    [[nodiscard]] int calcWireLength() const;
    [[nodiscard]] int calcWireLength(const std::vector<FacilityNode>& nodes, PortPairCache* cacheOverride = nullptr) const;
    [[nodiscard]] int calcWireLength(const std::vector<FacilityNode>& nodes,
                                     const std::vector<LogicNet>& activeNets,
                                     PortPairCache* cacheOverride = nullptr) const;
    /** @return Wirelength using the active SAConfig mode (simplified vs port-based). */
    [[nodiscard]] int calcActiveWireLength(const std::vector<FacilityNode>& nodes,
                                           PortPairCache* cacheOverride = nullptr,
                                           bool bypassPortCache = false) const;
    [[nodiscard]] int calcActiveWireLength(const std::vector<FacilityNode>& nodes,
                                           const std::vector<LogicNet>& activeNets,
                                           PortPairCache* cacheOverride = nullptr,
                                           bool bypassPortCache = false) const;
    /** @return Total area of all building overlaps. */
    [[nodiscard]] int calcOverlapArea() const;
    /** @return Penalty for facilities not being within a pylon's range. */
    [[nodiscard]] int calcPowerPenalty() const;
    [[nodiscard]] int calcPowerPenalty(const std::vector<FacilityNode>& nodes) const;
    /** @return Penalty for Valley/Wolong IO attachment constraints. */
    [[nodiscard]] int calcIOLinePenalty() const;
    [[nodiscard]] int calcIOLinePenalty(const std::vector<FacilityNode>& nodes) const;
    [[nodiscard]] int calcIOLinePenalty(const std::vector<FacilityNode>& nodes, int gridW, int gridH) const;
    [[nodiscard]] int calcIOLinePenalty(const std::vector<FacilityNode>& nodes,
                                        const std::vector<LogicNet>& activeNets,
                                        int gridW, int gridH) const;

private:
    [[nodiscard]] int calcWireLengthMapped(const std::vector<FacilityNode>& nodes,
                                           const std::vector<std::pair<int, int>>& netPairs,
                                           const std::vector<TransportKind>& netKinds,
                                           PortPairCache* cacheOverride) const;
    [[nodiscard]] int calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes) const;
    [[nodiscard]] int calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes,
                                               const std::vector<LogicNet>& activeNets) const;
    [[nodiscard]] int calcSimplifiedWireLengthMapped(const std::vector<FacilityNode>& nodes,
                                                     const std::vector<std::pair<int, int>>& netPairs,
                                                     const std::vector<TransportKind>& netKinds) const;
    void recalculateNetMetrics(int& outUnrouted, int& outBends) const;
    [[nodiscard]] std::vector<RoutedNet> evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute,
                                                        const std::vector<LogicNet>& activeNets,
                                                        RouterWorkspace* workspace = nullptr) const;
    [[nodiscard]] std::vector<RoutedNet> evaluateRoutesIncremental(const std::vector<FacilityNode>& nodesToRoute,
                                                                   const std::vector<LogicNet>& activeNets,
                                                                   int gridW, int gridH,
                                                                   const std::vector<int>& changedNodeIndices,
                                                                   const std::vector<std::vector<int>>& nodeToNets,
                                                                   RouterWorkspace* workspace = nullptr) const;

    void rebuildThreadTopologyCache(ThreadState& state) const;
    bool tryDepotIOPoolMove(ThreadState& state,
                            const FixedOutlineGrid& localGrid,
                            bool hasGrid,
                            float T,
                            std::mt19937& localRng,
                            RouteCache* routeCacheOverride,
                            bool syncRoutingOut,
                            bool useIncRouter,
                            const RouterOptions& routerOpts,
                            bool& outAttempted);
    bool tryWolongBusClusterMove(ThreadState& state,
                                 const FixedOutlineGrid& localGrid,
                                 bool hasGrid,
                                 float T,
                                 std::mt19937& localRng,
                                 RouteCache* routeCacheOverride,
                                 bool syncRoutingOut,
                                 bool useIncRouter,
                                 const RouterOptions& routerOpts,
                                 bool& outAttempted,
                                 int forcedPortIdx = -1);
    bool tryConnectedClusterMove(ThreadState& state,
                                 const FixedOutlineGrid& localGrid,
                                 bool hasGrid,
                                 float T,
                                 std::mt19937& localRng,
                                 RouteCache* routeCacheOverride,
                                 bool syncRoutingOut,
                                 bool useIncRouter,
                                 const RouterOptions& routerOpts,
                                 bool& outAttempted);
    bool tryRigidClusterMove(ThreadState& state,
                             const std::vector<int>& cluster,
                             const FixedOutlineGrid& localGrid,
                             bool hasGrid,
                             float T,
                             std::mt19937& localRng,
                             RouteCache* routeCacheOverride,
                             bool syncRoutingOut,
                             bool useIncRouter,
                             const RouterOptions& routerOpts,
                             bool& outAttempted);

    void rebuildNetIndicesUnlocked();
    void rebuildStaticNodeMetaUnlocked();
    void refreshStateUnlocked();
    void updateBestStatesUnlocked(const LayoutState& candidate);
    void recordParetoPointUnlocked(const LayoutState& candidate,
                                   const std::vector<RoutedNet>* routesOverride = nullptr);
    [[nodiscard]] bool isNodePoweredFast(const FacilityNode& node,
                                           const std::vector<FacilityNode>& nodes) const noexcept;
    [[nodiscard]] int calcPowerPenaltyFast(const std::vector<FacilityNode>& nodes) const noexcept;
    [[nodiscard]] int calcSingleValleyIOPenalty(const FacilityNode& node) const noexcept;

    std::vector<FacilityNode> initialState_;
    std::vector<LogicNet> initialNets_;
    std::vector<LogicNet> snapshotNets_;
    std::vector<FacilityNode> pendingSnapshot_;
    std::vector<LogicNet> pendingSnapshotNets_;
    std::vector<LogicNet> emptyNets_;
    std::mt19937 rng_;
    std::vector<std::pair<int, int>> mappedNetIndices_;
    std::vector<TransportKind> mappedNetTransports_;
    std::vector<std::vector<int>> nodeIdxToNets_;

    // Precomputed topology/catalog metadata (rebuilt only on topology/pin/config sync, read-only in SA).
    std::vector<int> movableIndices_;
    std::vector<int> pylonIndices_;
    std::vector<int> nodePowerReach_;
    std::vector<uint8_t> nodeConsumesPower_;
    std::vector<uint8_t> nodeIsLoaderOrUnloader_;
    std::vector<uint8_t> nodeIsWolongIOMember_;
    std::vector<int> depotOutputProviderIndices_;
    std::vector<int> depotInputSinkIndices_;
    std::vector<int> nodeDepotOutCap_;
    std::vector<int> nodeDepotInCap_;
    std::vector<int> depotBusPortIndices_;
    int staticRegionPenalty_ = 0;
    bool hasConduitNets_ = false;

    mutable PortPairCache portCache_;
    std::atomic<uint64_t> portExitGuardRejections_{0};
    std::atomic<uint64_t> portExitGuardRetriesUsed_{0};
    std::atomic<uint64_t> autoShrinkProbes_{0};
    mutable RouteCache routeCache_;
    mutable RouterWorkspace sharedRouterWorkspace_;
    mutable std::mutex routeCacheMutex_;
    mutable std::shared_mutex stateMutex_;

    ThreadState stWorkerState_;
    bool stWorkerSynced_ = false;

    int lastLPAttemptIter_ = -1000000;
    uint64_t lastLPAttemptSignature_ = 0;
    int lastShrinkFailIter_ = -1000000;
    uint64_t lastShrinkFailSig_ = 0;
    std::vector<ParetoPoint> paretoFrontier_;
};
