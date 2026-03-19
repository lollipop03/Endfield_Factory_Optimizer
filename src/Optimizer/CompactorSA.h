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

    void init(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets, FixedOutlineGrid& grid);
    void start();
    void stop();
    void reset();
    void restoreSnapshot();

    // Run a batch of SA iterations (call per frame for animation)
    void runBatch(int stepsPerFrame);
    void runHeadless(int totalSteps);

    // Energy function
    float calcEnergy() const;
    float calcWireLength() const;
    float calcOverlapArea() const;
    float calcConnectionPenalty() const;

private:
    std::mt19937 rng_;
    std::vector<FacilityNode> initialState_;

    void stopAndRestoreBest();
    void perturbRandom();
    void undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot);
};
