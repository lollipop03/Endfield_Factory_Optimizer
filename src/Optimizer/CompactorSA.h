#pragma once
#include "../Core/FacilityNode.h"
#include "../Core/LogicNet.h"
#include "FixedOutlineGrid.h"
#include <vector>
#include <random>
#include <cmath>

class CompactorSA {
public:
    // SA parameters
    float temperature = 1000.0f;
    float coolingRate = 0.9995f;
    float minTemperature = 0.01f;
    float alpha = 1.0f;   // wire length weight
    float beta = 100.0f;  // overlap penalty weight
    float gamma = 50.0f;  // out-of-bounds penalty weight
    float delta = 30.0f;  // connection spacing penalty weight
    float epsilon = 500.0f; // unrouted net penalty weight

    // State
    std::vector<FacilityNode>* nodes = nullptr;
    const std::vector<LogicNet>* nets = nullptr;
    FixedOutlineGrid* grid = nullptr;

    bool isRunning = false;
    int iterationCount = 0;
    float currentEnergy = 0.0f;
    float bestEnergy = 1e18f;
    std::vector<FacilityNode> bestState;
    float bestValidEnergy = 1e18f;
    std::vector<FacilityNode> bestValidState;
    int bestValidGridWidth = -1;
    int bestValidGridHeight = -1;
    std::vector<FacilityNode> snapshotState;

    CompactorSA() : rng_(std::random_device{}()) {}

    /** @brief Initializes the optimizer with layout and constraints. */
    void init(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, FixedOutlineGrid& grid);
    void start();
    void stop();
    void reset();
    /** @brief Restores the last manual snapshot. */
    void restoreSnapshot();

    /** @brief Executes a fixed number of cooling steps. */
    void runBatch(int stepsPerFrame);
    /** @brief Runs the optimizer without UI updates (init feature). */
    void runHeadless(int totalSteps);

    // --- Energy Components ---
    /** @return Weighted sum of all cost terms ($E = \alpha L + \beta O + \gamma B ...$). */
    float calcEnergy() const;
    /** @return Total estimated wirelength across all nets. */
    float calcWireLength() const;
    /** @return Total area of all building overlaps. */
    float calcOverlapArea() const;
    /** @return Penalty for ports being inside buildings or disconnected. */
    float calcConnectionPenalty() const;

private:
    std::mt19937 rng_;
    std::vector<FacilityNode> initialState_;

    void stopAndRestoreBest();
    void perturbRandom();
    void undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot);
};
