#include "CompactorSA.h"
#include <algorithm>

void CompactorSA::init(std::vector<FacilityNode>& n, const std::vector<LogicNet>& ne, FixedOutlineGrid& g) {
    nodes = &n;
    nets = &ne;
    grid = &g;
    initialState_ = n;
    currentEnergy = calcEnergy();
    bestEnergy = currentEnergy;
    bestState = n;
    iterationCount = 0;
}

void CompactorSA::start() {
    isRunning = true;
    iterationCount = 0;
    if (nodes) snapshotState = *nodes;
}

void CompactorSA::stop() {
    isRunning = false;
}

void CompactorSA::reset() {
    isRunning = false;
    if (nodes) *nodes = initialState_;
    temperature = 1000.0f;
    iterationCount = 0;
    currentEnergy = calcEnergy();
    bestEnergy = currentEnergy;
    bestState = initialState_;
    snapshotState.clear();
}

void CompactorSA::restoreSnapshot() {
    isRunning = false;
    if (nodes && !snapshotState.empty()) {
        *nodes = snapshotState;
        currentEnergy = calcEnergy();
        bestEnergy = currentEnergy;
        bestState = snapshotState;
        iterationCount = 0;
    }
}

float CompactorSA::calcWireLength() const {
    float total = 0.0f;
    for (const auto& net : *nets) {
        if (net.srcId < 0 || net.srcId >= (int)nodes->size()) continue;
        if (net.dstId < 0 || net.dstId >= (int)nodes->size()) continue;
        const auto& a = (*nodes)[net.srcId];
        const auto& b = (*nodes)[net.dstId];
        total += std::abs(a.centerX() - b.centerX()) + std::abs(a.centerY() - b.centerY());
    }
    return total;
}

float CompactorSA::calcOverlapArea() const {
    float total = 0.0f;
    for (size_t i = 0; i < nodes->size(); i++) {
        for (size_t j = i + 1; j < nodes->size(); j++) {
            total += (float)(*nodes)[i].overlapArea((*nodes)[j]);
        }
    }
    return total;
}

float CompactorSA::calcEnergy() const {
    float wireLen = calcWireLength();
    float overlap = calcOverlapArea();
    float oob = grid->calcOutOfBoundsPenalty(*nodes);
    return alpha * wireLen + beta * overlap + gamma * oob;
}

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !nodes || !nets || !grid) return;
    if (temperature < minTemperature) {
        *nodes = bestState;
        isRunning = false;
        currentEnergy = bestEnergy;
        return;
    }

    int n = (int)nodes->size();
    if (n == 0) return;

    for (int step = 0; step < stepsPerFrame; step++) {
        perturbRandom();
        temperature *= coolingRate;
        iterationCount++;

        if (temperature < minTemperature) {
            *nodes = bestState;
            isRunning = false;
            currentEnergy = bestEnergy;
            break;
        }
    }
}

void CompactorSA::perturbRandom() {
    int n = (int)nodes->size();
    if (n == 0) return;

    std::uniform_int_distribution<int> nodeDist(0, n - 1);
    std::uniform_int_distribution<int> actionDist(0, 2);
    int action = actionDist(rng_);

    // Save state for undo
    auto backup = *nodes;
    float oldEnergy = currentEnergy;

    switch (action) {
        case 0: {
            // Swap positions of two random nodes
            int a = nodeDist(rng_);
            int b = nodeDist(rng_);
            if (a != b) {
                std::swap((*nodes)[a].x, (*nodes)[b].x);
                std::swap((*nodes)[a].y, (*nodes)[b].y);
            }
            break;
        }
        case 1: {
            // Rotate a random node by 90 degrees
            int idx = nodeDist(rng_);
            (*nodes)[idx].rotation = ((*nodes)[idx].rotation + 90) % 360;
            break;
        }
        case 2: {
            // Move a random node to a new random position within/near grid
            int idx = nodeDist(rng_);
            int maxX = grid->width + 4;
            int maxY = grid->height + 4;
            std::uniform_int_distribution<int> xDist(-2, maxX);
            std::uniform_int_distribution<int> yDist(-2, maxY);
            (*nodes)[idx].x = xDist(rng_);
            (*nodes)[idx].y = yDist(rng_);
            break;
        }
    }

    float newEnergy = calcEnergy();
    float deltaE = newEnergy - oldEnergy;

    std::uniform_real_distribution<float> prob(0.0f, 1.0f);
    if (deltaE < 0 || prob(rng_) < std::exp(-deltaE / temperature)) {
        // Accept
        currentEnergy = newEnergy;
        if (newEnergy < bestEnergy) {
            bestEnergy = newEnergy;
            bestState = *nodes;
        }
    } else {
        // Reject — restore backup
        *nodes = backup;
    }
}

void CompactorSA::undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot) {
    if (nodeIdx >= 0 && nodeIdx < (int)nodes->size()) {
        (*nodes)[nodeIdx].x = oldX;
        (*nodes)[nodeIdx].y = oldY;
        (*nodes)[nodeIdx].rotation = oldRot;
    }
}
