#pragma once
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include "FixedOutlineGrid.h"
#include "Router.h"
#include <vector>
#include <random>
#include <cmath>
#include <mutex>
#include <atomic>

class CompactorMT;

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
    /** @brief Configuration weights and temperature parameters. */
    struct SAConfig {
        float initialTemp = 1000.0f;
        float coolingRate = 0.9995f;
        float minTemperature = 0.01f;
        float alpha = 1.0f;   // wire length weight
        float beta = 100.0f;  // overlap penalty weight
        float gamma = 50.0f;  // out-of-bounds penalty weight
        float epsilon = 500.0f; // unrouted net penalty weight
        float zeta = 10.0f;     // bend count penalty weight
        float eta = 20.0f;      // intersection count penalty weight
        float theta = 100.0f;  // power supply penalty weight
        bool enableDynamicPorts = true; // allow routing port swaps
    };

    struct LayoutState {
        std::vector<FacilityNode> nodes;
        float energy = 1e18f;
        float curWireLen = 0.0f;
        float curOverlap = 0.0f;
        float curOOB = 0.0f;
        float curPowerPenalty = 0.0f;
        int curUnrouted = 0;
        float curBends = 0.0f;
        float curIntersections = 0.0f;
        int gridW = -1;
        int gridH = -1;
        
        void clear() {
            nodes.clear();
            energy = 1e18f;
        }

        void copyFrom(const LayoutState& other) {
            nodes = other.nodes;
            energy = other.energy;
            curWireLen = other.curWireLen;
            curOverlap = other.curOverlap;
            curOOB = other.curOOB;
            curPowerPenalty = other.curPowerPenalty;
            curUnrouted = other.curUnrouted;
            curBends = other.curBends;
            curIntersections = other.curIntersections;
            gridW = other.gridW;
            gridH = other.gridH;
        }
    };

    /** @brief Thread-local state for worker threads. */
    struct ThreadState : public LayoutState {
        float lastAcceptEnergy = 1e18f;
        
        void copyFrom(const LayoutState& other) {
            LayoutState::copyFrom(other);
            lastAcceptEnergy = other.energy;
        }
    };

    SAConfig config;
    float temperature = 1000.0f;

    bool isRunning = false;
    std::atomic<int> iterationCount{0};

    LayoutState currentState;
    LayoutState bestState;
    LayoutState bestValidState;

    int bestValidGridWidth = -1;
    int bestValidGridHeight = -1;
    bool bestValidStateIsStale = false;
    std::vector<FacilityNode> snapshotState;

    CompactorSA() : rng_(std::random_device{}()) {}

    /** @brief Initializes the optimizer with layout and constraints. */
    void init(const std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, FixedOutlineGrid& grid);
    
    /** @brief Thread-safe retrieval of current working nodes. */
    void getLatestNodes(std::vector<FacilityNode>& outNodes) const;
    void start();
    void stop();
    void reset();
    /** @brief Restores the last manual snapshot. */
    void restoreSnapshot();

    /** @brief Marks bestValidState as stale when nodes/nets are modified. */
    void invalidateBestValidState();
    /** @brief Checks if a valid, non-stale bestValidState exists. */
    bool hasBestValidState() const;

    /** @brief Synchronizes the internal state with external nodes and routing results. */
    void syncState(const std::vector<FacilityNode>& externalNodes, const std::vector<RoutedNet>& routedNets = {});

    /** @brief Executes a fixed number of cooling steps. */
    void runBatch(int stepsPerFrame);
    /** @brief Runs the optimizer without UI updates (init feature). */
    void runHeadless(int totalSteps);

    // --- MT-SA Bridge Methods (Thread-Safe) ---
    /** @brief Synchronizes local worker state with global best if global is better. */
    void syncPull(ThreadState& local, float& outT);
    /** @brief Pushes a local improvement to the global state if it is better. Synchronizes temperature. */
    void syncPush(const ThreadState& local, float localT);

    // --- Core Operations ---
    /** @brief Internal core perturbation logic used by single-threaded and parallel optimizers. */
    void perturbLocal(ThreadState& state, float T, std::mt19937& localRng);

    // --- Energy Components ---
    /** @brief Recomputes all energy components fully and refreshes tracked state ($E = \alpha L + \beta O + \gamma B ...$). */
    void refreshState();
    /** @return Total estimated wirelength across all nets. */
    float calcWireLength() const;
    /** @return Total area of all building overlaps. */
    float calcOverlapArea() const;
    /** @return Area of overlap for a single building against all others. */
    float calcOverlapAreaForNode(const FacilityNode& node, int skipIdx) const;
    /** @return Penalty for facilities not being within a pylon's range. */
    float calcPowerPenalty() const;
    float calcPowerPenalty(const std::vector<FacilityNode>& nodes) const;

    void recalculateNetMetrics(int& outUnrouted, float& outBends, float& outIntersections) const;
    std::vector<RoutedNet> evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute) const;

    std::vector<FacilityNode> initialState_;
    std::mt19937 rng_;

    // State
    const std::vector<LogicNet>* nets = nullptr;
    std::vector<std::pair<int, int>> mappedNetIndices;
    FixedOutlineGrid* grid = nullptr;

private:
    void stopAndRestoreBest();
    void perturbRandom();
    void undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot);

    mutable std::mutex stateMutex; // Protects current nodes and energy
};
