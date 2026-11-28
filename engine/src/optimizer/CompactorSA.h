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
#include <array>
#include <map>
#include <limits>

constexpr int PENALTY_SCALE = 1000;

// Helper: Convert float penalty to scaled integer
inline int toScaledInt(float value) {
    return static_cast<int>(value * PENALTY_SCALE);
}

// Helper: Convert scaled integer back to float (for display/debugging)
inline float toFloat(int scaledValue) {
    return static_cast<float>(scaledValue) / PENALTY_SCALE;
}

class CompactorMT;

/** 
 * @struct PortPairCache
 * @brief Caches best port pair selections for each net to avoid O(P²) recalculation.
 * 
 * Maps (netIdx) -> (srcPortIdx, dstPortIdx) for fast lookup.
 * Entries are invalidated when source or destination nodes move.
 */
struct PortPairCache {
    std::map<int, std::pair<int, int>> bestPairs; // netIdx -> (srcPortIdx, dstPortIdx)
    void clear() { bestPairs.clear(); }
    void invalidateNet(int netIdx) { bestPairs.erase(netIdx); }
};

struct NodeSnapshot {
    int id;
    uint16_t x;
    uint16_t y;
    uint8_t rotation;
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
    // Forward declaration for Delta struct
    struct Delta;

    struct SAConfig {
        // Temperature parameters (float, used in SA acceptance formula)
        float initialTemp = 50.0f;
        float coolingRate = 0.9998f;
        float minTemperature = 0.001f;

        int alpha = 1;      // wire length weight
        int beta = 100;     // overlap penalty weight
        int gamma = 500;     // out-of-bounds penalty weight
        int epsilon = 500;  // unrouted net penalty weight
        int zeta = 10;      // bend count penalty weight
        int theta = 100;    // power supply penalty weight
        int iota = 200;     // IO line attachment penalty weight
        
        // Feature flags
        bool enableDynamicPorts = true; // allow routing port swaps
        bool useSimplifiedWireLength = true; // Use simplified (center-to-center) wire length during SA
    };

    struct LayoutState {
        std::vector<FacilityNode> nodes;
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
        
        // Old node storage for efficient rollback without recalculation
        std::array<FacilityNode, 2> oldNodes;
        
        /** @brief Returns true if hard placement/routing/power constraints are satisfied. */
        [[nodiscard]] bool isValid() const noexcept {
            return curOverlap == 0 && curOOB == 0 && curUnrouted == 0 && curPowerPenalty == 0 && curIOLinePenalty == 0;
        }
        
        /** @brief Atomically update both nodes and routing (maintains invariant). */
        void updateNodesAndRouting(const std::vector<FacilityNode>& newNodes, const std::vector<RoutedNet>& newRouting) {
            nodes = newNodes;
            routing = newRouting;
        }
        
        void clear() {
            nodes.clear();
            routing.clear();
            energy = std::numeric_limits<int64_t>::max();
        }

        void copyFrom(const LayoutState& other) {
            nodes = other.nodes;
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

        /**
         * @brief Applies a delta to the current state metrics.
         * 
         * Only the changed penalty components need to be recomputed. 
         * 
         * @param d Delta containing changes to each penalty component
         */
        void applyDelta(const Delta& d) {
            curWireLen += d.wireLen;
            curOverlap += d.overlap;
            curOOB += d.oob;
            curPowerPenalty += d.power;
            curUnrouted += d.unrouted;
            curBends += d.bends;
            curIOLinePenalty += d.ioLine;

            // Recalculate total energy
            // Note: config is not accessible here, so energy must be calculated externally
        }
        
#ifdef DEBUG_OUTPUT
        /** @brief Validates that tracked state matches recalculated metrics (debug only). */
        bool validateState(const CompactorSA& optimizer) const;
#endif
    };

    struct Delta {
        int wireLen = 0;
        int overlap = 0;
        int oob = 0;
        int power = 0;
        int unrouted = 0;
        int bends = 0;
        int ioLine = 0;

        
        void clear() {
            wireLen = overlap = oob = power = bends = ioLine = 0;
            unrouted = 0;
        }
    };

    /** @brief Thread-local state for worker threads. */
    struct ThreadState : public LayoutState {
        int64_t lastAcceptEnergy = std::numeric_limits<int64_t>::max();
        PortPairCache portCache;  // Thread-local port cache to avoid races
        
        void copyFrom(const LayoutState& other) {
            LayoutState::copyFrom(other);
            lastAcceptEnergy = other.energy;
            // Don't copy portCache - each thread maintains its own
        }
    };

    SAConfig config;
    float temperature = config.initialTemp;

    std::atomic<bool> isRunning{false};
    std::atomic<int> iterationCount{0};

    LayoutState currentState;
    LayoutState bestState;
    LayoutState bestValidState;

    std::vector<FacilityNode> snapshotState;

    CompactorSA() : rng_(std::random_device{}()) {}

    /** @brief Initializes the optimizer with layout and constraints. */
    void init(const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, FixedOutlineGrid& grid, const IOLineConfig* ioCfg = nullptr);
    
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

    /** @brief Thread-safe read of current node positions for display/GUI. */
    void getLatestNodes(std::vector<FacilityNode>& outNodes) const;
    /** @brief Thread-safe read of current routing for display/GUI. */
    void getLatestRouting(std::vector<RoutedNet>& outRouting) const;
    /** @brief Thread-safe atomic read of both nodes and routing for consistent GUI display. */
    void getLatestState(std::vector<FacilityNode>& outNodes, std::vector<RoutedNet>& outRouting) const;
    /** @brief Thread-safe snapshot of scalar stats and grid dimensions. */
    [[nodiscard]] StatsSnapshot getStatsSnapshot() const;
    /** @brief Thread-safe initialization of state/snapshot/best before MT-SA workers start. */
    void prepareParallelRun();
    
    void start();
    void stop();
    void stopAndRestoreBest(); // Restore currentState to bestState and stop
    void reset();
    /** @brief Restores the last manual snapshot. */
    void restoreSnapshot();

    /** @brief Checks if a valid bestValidState exists. */
    bool hasBestValidState() const;

    /** @brief Synchronizes the internal state with external nodes and routing results. */
    void syncState(const std::vector<FacilityNode>& externalNodes, const std::vector<RoutedNet>& routedNets = {});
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
    /** @brief Runs the optimizer without UI updates (init feature). */
    void runHeadless(int totalSteps);

    // --- MT-SA Bridge Methods (Thread-Safe) ---
    /** @brief Synchronizes local worker state with global best if global is better. */
    void syncPull(ThreadState& local, float& outT);
    /** @brief Pushes a local state to global state and advances global cooling by completedSteps. */
    void syncPush(const ThreadState& local, int completedSteps);

    // --- Core Operations ---
    /**
     * @brief Internal core perturbation logic used by single-threaded and parallel optimizers.
     * @param routeCacheOverride Optional cache for MT workers. If null, shared SA route cache is used.
     */
    void perturbLocal(ThreadState& state, float T, std::mt19937& localRng, RouteCache* routeCacheOverride = nullptr);

    // --- Energy Components ---
    /** @brief Recomputes all energy components fully and refreshes tracked state ($E = \alpha L + \beta O + \gamma B ...$). */
    void refreshState();
    /** @return Total estimated wirelength across all nets (with port matching and caching). */
    [[nodiscard]] int calcWireLength() const;
    [[nodiscard]] int calcWireLength(const std::vector<FacilityNode>& nodes, PortPairCache* cacheOverride = nullptr) const;
    /** @return Total estimated wirelength using simplified center-to-center distance. */
    [[nodiscard]] int calcSimplifiedWireLength() const;
    [[nodiscard]] int calcSimplifiedWireLength(const std::vector<FacilityNode>& nodes) const;
    /** @return Total area of all building overlaps. */
    [[nodiscard]] int calcOverlapArea() const;
    /** @return Area of overlap for a single building against all others. */
    [[nodiscard]] int calcOverlapAreaForNode(const FacilityNode& node, int skipIdx) const;
    /** @return Penalty for facilities not being within a pylon's range. */
    [[nodiscard]] int calcPowerPenalty() const;
    [[nodiscard]] int calcPowerPenalty(const std::vector<FacilityNode>& nodes) const;
    /** @return Penalty for Valley/Wolong IO attachment constraints. */
    [[nodiscard]] int calcIOLinePenalty() const;
    [[nodiscard]] int calcIOLinePenalty(const std::vector<FacilityNode>& nodes) const;

    void recalculateNetMetrics(int& outUnrouted, int& outBends) const;
    [[nodiscard]] std::vector<RoutedNet> evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute) const;
    [[nodiscard]] std::vector<RoutedNet> evaluateRoutesIncremental(const std::vector<FacilityNode>& nodesToRoute,
                                                     const std::vector<int>& changedNodeIds) const;
    
    Delta calcWireLengthDelta(int nodeIdx, const FacilityNode& oldNode) const;
    Delta calcPowerPenaltyDelta(int nodeIdx, const FacilityNode& oldNode) const;

    std::vector<FacilityNode> initialState_;
    std::mt19937 rng_;

    // State
    const std::vector<LogicNet>* nets = nullptr;
    std::vector<std::pair<int, int>> mappedNetIndices;
    FixedOutlineGrid* grid = nullptr;
    const IOLineConfig* ioLineConfig = nullptr;
    
    // Port pair cache for wire length optimization
    mutable PortPairCache portCache;
    mutable RouteCache routeCache;
    mutable std::mutex routeCacheMutex;
    // Reused scratch buffers to reduce temporary allocations in hot paths.
    mutable std::vector<RoutedNet> routeBuffer;
    mutable std::vector<NodeSnapshot> nodeSnapshots;

private:
    void refreshStateUnlocked();
    void updateBestStatesUnlocked(const LayoutState& candidate);
    void perturbRandom();
    void undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot);

    mutable std::shared_mutex stateMutex; // Protects current nodes and energy
    int lastLPAttemptIter_ = -1000000;
    uint64_t lastLPAttemptSignature_ = 0;
};
