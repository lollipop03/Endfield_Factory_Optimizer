/** @file CompactorSA.cpp - Simulated Annealing core optimization loop. */
#include "CompactorSA.h"
#include "Router.h"
#include <algorithm>
#include <cmath>
#include <random>
#include <set>
#include <utility>

void CompactorSA::init(std::vector<FacilityNode>& n, const std::vector<LogicNet>& ne, FixedOutlineGrid& g) {
    nodes = &n;
    nets = &ne;
    grid = &g;
    initialState_ = n;
    currentEnergy = calcEnergy();
    bestEnergy = currentEnergy;
    bestState = n;
    bestValidEnergy = 1e18f;
    bestValidState.clear();
    bestValidGridWidth = -1;
    bestValidGridHeight = -1;
    iterationCount = 0;
}

void CompactorSA::start() {
    isRunning = true;
    iterationCount = 0;
    bestValidEnergy = 1e18f;
    bestValidState.clear();
    bestValidGridWidth = grid ? grid->width : -1;
    bestValidGridHeight = grid ? grid->height : -1;

    // If initial is already valid, save it
    float overlap = calcOverlapArea();
    float oob = grid ? grid->calcOutOfBoundsPenalty(*nodes) : 0.0f;
    float conn = calcConnectionPenalty();
    if (overlap == 0 && oob == 0 && conn == 0) {
        bestValidEnergy = calcEnergy();
        bestValidState = *nodes;
        bestValidGridWidth = grid ? grid->width : -1;
        bestValidGridHeight = grid ? grid->height : -1;
    }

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
    bestValidEnergy = 1e18f;
    bestValidState.clear();
    bestValidGridWidth = -1;
    bestValidGridHeight = -1;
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
    std::set<std::pair<int, int>> usedPorts;

    for (const auto& net : *nets) {
        if (net.srcId < 0 || net.srcId >= (int)nodes->size()) continue;
        if (net.dstId < 0 || net.dstId >= (int)nodes->size()) continue;
        const auto& a = (*nodes)[net.srcId];
        const auto& b = (*nodes)[net.dstId];

        auto aOuts = a.getWorldOutputs();
        auto bIns = b.getWorldInputs();
        
        float minDist = 1e9f;
        std::pair<int, int> bestPo, bestPi;

        for (const auto& po : aOuts) {
            if (usedPorts.count({po.x, po.y})) continue;
            for (const auto& pi : bIns) {
                if (usedPorts.count({pi.x, pi.y})) continue;
                float dist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
                if (dist < minDist) { 
                    minDist = dist; 
                    bestPo = {po.x, po.y};
                    bestPi = {pi.x, pi.y};
                }
            }
        }
        
        // Fallback to center distance if no ports exist or all are used
        if (minDist == 1e9f) {
            minDist = std::abs(a.centerX() - b.centerX()) + std::abs(a.centerY() - b.centerY());
        } else {
            usedPorts.insert(bestPo);
            usedPorts.insert(bestPi);
        }
        total += minDist;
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

float CompactorSA::calcConnectionPenalty() const {
    float violations = 0.0f;
    for (const auto& net : *nets) {
        if (net.srcId < 0 || net.srcId >= (int)nodes->size()) continue;
        if (net.dstId < 0 || net.dstId >= (int)nodes->size()) continue;

        const auto& a = (*nodes)[net.srcId];
        const auto& b = (*nodes)[net.dstId];

        int ax1 = a.x, ax2 = a.x + a.getW();
        int ay1 = a.y, ay2 = a.y + a.getH();
        int bx1 = b.x, bx2 = b.x + b.getW();
        int by1 = b.y, by2 = b.y + b.getH();

        // Check horizontal overlap and vertical gap
        int overlapX = std::max(0, std::min(ax2, bx2) - std::max(ax1, bx1));
        int gapY = std::max(0, std::max(ay1 - by2, by1 - ay2));
        if (overlapX > 0 && gapY < 1) violations += 1.0f;

        // Check vertical overlap and horizontal gap
        int overlapY = std::max(0, std::min(ay2, by2) - std::max(ay1, by1));
        int gapX = std::max(0, std::max(ax1 - bx2, bx1 - ax2));
        if (overlapY > 0 && gapX < 1) violations += 1.0f;
    }
    return violations;
}

float CompactorSA::calcEnergy() const {
    float wireLen = calcWireLength();
    float overlap = calcOverlapArea();
    float oob = grid ? grid->calcOutOfBoundsPenalty(*nodes) : 0.0f;
    float conn = calcConnectionPenalty();
    
    int unroutedCount = 0;
    if (grid && epsilon > 0) {
        auto routes = Router::routeAll(*nodes, *nets, grid->width, grid->height);
        for (const auto& r : routes) if (!r.success) unroutedCount++;
    }

    return alpha * wireLen + beta * overlap + gamma * oob + delta * conn + epsilon * unroutedCount;
}

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !nodes || !nets || !grid) return;
    if (temperature < minTemperature) {
        stopAndRestoreBest();
        return;
    }

    int n = (int)nodes->size();
    if (n == 0) return;

    for (int step = 0; step < stepsPerFrame; step++) {
        perturbRandom();
        temperature *= coolingRate;
        iterationCount++;

        if (temperature < minTemperature) {
            stopAndRestoreBest();
            break;
        }
    }
}

void CompactorSA::runHeadless(int totalSteps) {
    if (!nodes || !nets || !grid) return;
    for (int i = 0; i < totalSteps; i++) {
        perturbRandom();
        temperature *= coolingRate;
        iterationCount++;
        if (temperature < minTemperature) {
            stopAndRestoreBest();
            return;
        }
    }

    stopAndRestoreBest();
}

void CompactorSA::stopAndRestoreBest() {
    if (!bestValidState.empty()) {
        *nodes = bestValidState;
        if (grid && bestValidGridWidth > 0 && bestValidGridHeight > 0) {
            grid->width = bestValidGridWidth;
            grid->height = bestValidGridHeight;
        }
        currentEnergy = bestValidEnergy;
    } else {
        *nodes = bestState;
        currentEnergy = bestEnergy;
    }
    isRunning = false;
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

        // Check for validity and update bestValidState
        float overlap = calcOverlapArea();
        float oob = grid ? grid->calcOutOfBoundsPenalty(*nodes) : 0.0f;
        float conn = calcConnectionPenalty();
        
        int unroutedCount = 0;
        if (grid) {
            auto routes = Router::routeAll(*nodes, *nets, grid->width, grid->height);
            for (const auto& r : routes) if (!r.success) unroutedCount++;
        }

        if (overlap == 0 && oob == 0 && conn == 0 && unroutedCount == 0) {
            int currentArea = grid ? (grid->width * grid->height) : 0;
            int bestArea = (bestValidGridWidth > 0 && bestValidGridHeight > 0) ? (bestValidGridWidth * bestValidGridHeight) : 1000000;

            if (currentArea < bestArea || (currentArea == bestArea && newEnergy <= bestValidEnergy)) {
                bestValidEnergy = newEnergy;
                bestValidState = *nodes;
                bestValidGridWidth = grid ? grid->width : -1;
                bestValidGridHeight = grid ? grid->height : -1;
            }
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
