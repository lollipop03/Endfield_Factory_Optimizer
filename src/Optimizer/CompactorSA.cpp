/** 
 * @file CompactorSA.cpp - Simulated Annealing core optimization loop. 
 * MT-SA strategy adapted from: 
 * Vales et al. (2003), "A parallel optimization approach for controlling 
 * allele diversity in conservation schemes," Mathematical Biosciences.
 */
#include "CompactorSA.h"
#include "../Core/Debug.h"
#include "Router.h"
#include <algorithm>
#include <cmath>
#include <random>
#include <set>
#include <utility>

void CompactorSA::init(const std::vector<FacilityNode>& n, const std::vector<LogicNet>& ne, FixedOutlineGrid& g) {
    DEBUG_LOG("SA", "Initializing optimizer with " << n.size() << " nodes, " << ne.size() << " nets");
    DEBUG_LOG("SA", "Grid dimensions: " << g.width << "x" << g.height);
    
    currentState.nodes = n;
    nets = &ne;
    grid = &g;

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
    refreshState();
    
    DEBUG_LOG("SA", "Initial state energy: " << currentState.energy);
    DEBUG_LOG("SA", "  Overlap: " << currentState.curOverlap 
              << " | OOB: " << currentState.curOOB 
              << " | Unrouted: " << currentState.curUnrouted);
    
    bestState.clear();
    bestGridWidth = -1;
    bestGridHeight = -1;
    bestStateIsStale = false;
    iterationCount = 0;
    temperature = config.initialTemp;
    isRunning = false;
}

void CompactorSA::getLatestNodes(std::vector<FacilityNode>& outNodes) const {
    std::lock_guard<std::mutex> lock(stateMutex);
    outNodes = currentState.nodes;
}

void CompactorSA::start() {
    DEBUG_LOG("SA", "Starting optimization");
    DEBUG_LOG("SA", "Temperature: " << config.initialTemp << " | Cooling: " << config.coolingRate);
    
    isRunning = true;
    iterationCount = 0;
    bestState.clear();
    bestGridWidth = grid ? grid->width : -1;
    bestGridHeight = grid ? grid->height : -1;

    // If initial is already valid, save it
    refreshState();
    if (currentState.curOverlap == 0 && currentState.curOOB == 0 && currentState.curUnrouted == 0 && currentState.curPowerPenalty == 0) {
        bestState = currentState;
        bestGridWidth = grid ? grid->width : -1;
        bestGridHeight = grid ? grid->height : -1;
        bestStateIsStale = false;
        DEBUG_LOG("SA", "Initial state is valid, saved as best state");
    }

    snapshotState = currentState.nodes;
}

void CompactorSA::stop() {
    isRunning = false;
}

void CompactorSA::reset() {
    isRunning = false;
    currentState.nodes = initialState_;
    temperature = 1000.0f;
    iterationCount = 0;
    
    refreshState();
    bestState.clear();
    bestGridWidth = -1;
    bestGridHeight = -1;
    bestStateIsStale = false;
    snapshotState.clear();
}

void CompactorSA::restoreSnapshot() {
    isRunning = false;
    if (!snapshotState.empty()) {
        currentState.nodes = snapshotState;
        
        refreshState();
        iterationCount = 0;
    }
}

void CompactorSA::invalidateBestState() {
    bestStateIsStale = true;
}

bool CompactorSA::hasBestState() const {
    return (bestState.energy < 1e17f) && !bestStateIsStale;
}

float CompactorSA::calcWireLength() const {
    float total = 0.0f;
    std::set<std::pair<int, int>> usedPorts;

    for (const auto& netP : mappedNetIndices) {
        const auto& a = currentState.nodes[netP.first];
        const auto& b = currentState.nodes[netP.second];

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
    for (size_t i = 0; i < currentState.nodes.size(); i++) {
        for (size_t j = i + 1; j < currentState.nodes.size(); j++) {
            total += (float)currentState.nodes[i].overlapArea(currentState.nodes[j]);
        }
    }
    return total;
}

float CompactorSA::calcOverlapAreaForNode(const FacilityNode& node, int skipIdx) const {
    float total = 0.0f;
    for (int i = 0; i < (int)currentState.nodes.size(); i++) {
        if (i == skipIdx) continue;
        total += (float)node.overlapArea(currentState.nodes[i]);
    }
    return total;
}


float CompactorSA::calcPowerPenalty() const {
    return calcPowerPenalty(currentState.nodes);
}

float CompactorSA::calcPowerPenalty(const std::vector<FacilityNode>& nodes) const {
    float violations = 0.0f;
    std::vector<const FacilityNode*> pylons;
    for (const auto& n : nodes) {
        if (n.typeId == PYLON_ID) pylons.push_back(&n);
    }

    for (const auto& n : nodes) {
        if (n.typeId == PYLON_ID) continue;
        const auto* ft = GameData::instance().getFacilityType(n.typeId);
        if (!ft || ft->powerConsumption <= 0) continue;

        bool powered = false;

        for (const auto* p : pylons) {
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

        if (!powered) violations += 1.0f;
    }
    return violations;
}

std::vector<RoutedNet> CompactorSA::evaluateRoutes(const std::vector<FacilityNode>& nodesToRoute) const {
    return Router::routeAll(nodesToRoute, *nets, grid->width, grid->height, config.zeta, config.eta, config.enableDynamicPorts);
}

void CompactorSA::recalculateNetMetrics(int& outUnrouted, float& outBends, float& outIntersections) const {
    outUnrouted = (int)nets->size();
    outBends = 0;
    outIntersections = 0;
    if (grid && config.epsilon > 0) {
        auto routes = evaluateRoutes(currentState.nodes);
        for (const auto& r : routes) {
            if (r.success) {
                outUnrouted--;
                outBends += r.bends;
                outIntersections += r.intersections;
            }
        }
    }
}

void CompactorSA::syncState(const std::vector<FacilityNode>& externalNodes, const std::vector<RoutedNet>& routedNets) {
    std::lock_guard<std::mutex> lock(stateMutex);
    currentState.nodes = externalNodes;
    
    // Basic stats from nodes
    currentState.curWireLen = calcWireLength();
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes) : 0.0f;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;

    // Routing stats
    if (!routedNets.empty()) {
        currentState.curUnrouted = (int)nets->size();
        currentState.curBends = 0;
        currentState.curIntersections = 0;
        for (const auto& r : routedNets) {
            if (r.success) {
                currentState.curUnrouted--;
                currentState.curBends += r.bends;
                currentState.curIntersections += r.intersections;
            }
        }
    } else {
        recalculateNetMetrics(currentState.curUnrouted, currentState.curBends, currentState.curIntersections);
    }

    // Energy calculation
    currentState.energy = config.alpha * currentState.curWireLen + config.beta * currentState.curOverlap + config.gamma * currentState.curOOB + 
                    config.epsilon * (float)currentState.curUnrouted + config.zeta * currentState.curBends + config.eta * currentState.curIntersections +
                    config.theta * currentState.curPowerPenalty;
}

void CompactorSA::refreshState() {
    std::lock_guard<std::mutex> lock(stateMutex);
    currentState.curWireLen = calcWireLength();
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes) : 0.0f;
    currentState.curPowerPenalty = calcPowerPenalty();
    currentState.gridW = grid ? grid->width : -1;
    currentState.gridH = grid ? grid->height : -1;
    
    recalculateNetMetrics(currentState.curUnrouted, currentState.curBends, currentState.curIntersections);
    
    currentState.energy = config.alpha * currentState.curWireLen + config.beta * currentState.curOverlap + config.gamma * currentState.curOOB + 
                    config.epsilon * (float)currentState.curUnrouted + config.zeta * currentState.curBends + config.eta * currentState.curIntersections +
                    config.theta * currentState.curPowerPenalty;
}

void CompactorSA::runBatch(int stepsPerFrame) {
    if (!isRunning || !nets || !grid) return;
    if (temperature < config.minTemperature) {
        stopAndRestoreBest();
        return;
    }

    int n = (int)currentState.nodes.size();
    if (n == 0) return;

    for (int step = 0; step < stepsPerFrame; step++) {
        perturbRandom();
        temperature *= config.coolingRate;
        iterationCount++;

        if (temperature < config.minTemperature) {
            stopAndRestoreBest();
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
    if (!bestState.nodes.empty()) {
        currentState = bestState;
    }
    isRunning = false;
}

void CompactorSA::perturbRandom() {
    ThreadState ts;
    static_cast<LayoutState&>(ts) = currentState;

    perturbLocal(ts, temperature, rng_);

    currentState = ts;

    if (currentState.curOverlap == 0 && currentState.curOOB == 0 && currentState.curUnrouted == 0 && currentState.curPowerPenalty == 0) {
        if (currentState.energy < bestState.energy) {
            DEBUG_LOG("SA", "NEW BEST STATE | Energy: " << currentState.energy 
                      << " | Grid: " << grid->width << "x" << grid->height);
            bestState = currentState;
            bestGridWidth = grid->width;
            bestGridHeight = grid->height;
            bestStateIsStale = false;
        }
    }
}
void CompactorSA::perturbLocal(ThreadState& state, float T, std::mt19937& localRng) {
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
        float area = 0;
        for (int i = 0; i < (int)state.nodes.size(); i++) {
            if (i == skipIdx) continue;
            area += node.overlapArea(state.nodes[i]);
        }
        return area;
    };

    float oldOverlapA = calcLocalOverlapForNode(oldNodeA, idxA);
    float oldOOBA = grid ? grid->calcOutOfBoundsPenalty(oldNodeA) : 0.0f;
    
    float oldOverlapB = 0, oldOOBB = 0;
    if (action == 0 && idxA != idxB) {
        oldOverlapB = calcLocalOverlapForNode(oldNodeB, idxB);
        oldOOBB = grid ? grid->calcOutOfBoundsPenalty(oldNodeB) : 0.0f;
    }

    const char* actionName = (action == 0) ? "SWAP" : (action == 1) ? "ROTATE" : "MOVE";
    
    switch (action) {
        case 0: {
            // Swap positions of two random nodes
            if (idxA != idxB) {
                std::swap(state.nodes[idxA].x, state.nodes[idxB].x);
                std::swap(state.nodes[idxA].y, state.nodes[idxB].y);
            } else return;
            break;
        }
        case 1: {
            state.nodes[idxA].rotation = (state.nodes[idxA].rotation + 90) % 360;
            break;
        }
        case 2: {
            std::uniform_int_distribution<int> xDist(-2, grid->width + 4);
            std::uniform_int_distribution<int> yDist(-2, grid->height + 4);
            state.nodes[idxA].x = xDist(localRng);
            state.nodes[idxA].y = yDist(localRng);
            break;
        }
    }

    float newOverlapA = calcLocalOverlapForNode(state.nodes[idxA], idxA);
    float newOOBA = grid ? grid->calcOutOfBoundsPenalty(state.nodes[idxA]) : 0.0f;
    
    float newOverlapB = 0, newOOBB = 0;
    if (action == 0 && idxA != idxB) {
        newOverlapB = calcLocalOverlapForNode(state.nodes[idxB], idxB);
        newOOBB = grid ? grid->calcOutOfBoundsPenalty(state.nodes[idxB]) : 0.0f;
        float oldABOverlap = oldNodeA.overlapArea(oldNodeB);
        float newABOverlap = state.nodes[idxA].overlapArea(state.nodes[idxB]);
        oldOverlapA -= oldABOverlap;
        newOverlapA -= newABOverlap;
    }

    float nextOverlap = state.curOverlap - oldOverlapA + newOverlapA - oldOverlapB + newOverlapB;
    float nextOOB = state.curOOB - oldOOBA + newOOBA - oldOOBB + newOOBB;
    
    // Wire length and Routing are still bottleneck O(N) or worse
    float nextWireLen = 0;
    for (const auto& netP : mappedNetIndices) {
        nextWireLen += std::abs(state.nodes[netP.first].x - state.nodes[netP.second].x) + 
                       std::abs(state.nodes[netP.first].y - state.nodes[netP.second].y);
    }
    
    float nextPower = calcPowerPenalty(state.nodes);
    
    int nextUnrouted; float nextBends, nextIntersects;
    auto routes = evaluateRoutes(state.nodes);
    nextUnrouted = (int)nets->size();
    nextBends = 0; nextIntersects = 0;
    for(const auto& r : routes) {
        if(r.success) {
            nextUnrouted--; nextBends += r.bends; nextIntersects += r.intersections;
        }
    }

    float nextEnergy = config.alpha * nextWireLen + config.beta * nextOverlap + config.gamma * nextOOB + 
                       config.epsilon * (float)nextUnrouted + config.zeta * nextBends + config.eta * nextIntersects +
                       config.theta * nextPower;

    float deltaE = nextEnergy - state.energy;
    std::uniform_real_distribution<float> prob(0.0f, 1.0f);

    bool accepted = false;
    if (deltaE <= 0 || prob(localRng) < std::exp(-deltaE / T)) {
        accepted = true;
        state.energy = nextEnergy;
        state.curOverlap = nextOverlap;
        state.curOOB = nextOOB;
        state.curWireLen = nextWireLen;
        state.curUnrouted = nextUnrouted;
        state.curBends = nextBends;
        state.curIntersections = nextIntersects;
        state.curPowerPenalty = nextPower;
        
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
    }
}
void CompactorSA::syncPull(ThreadState& local, float& outT) {
    std::lock_guard<std::mutex> lock(stateMutex);
    // If global state is significantly better than local, pull it
    if (currentState.energy < local.energy - 0.001f) {
        local.copyFrom(currentState);
    }
    // Synchronize temperature
    outT = temperature;
}

void CompactorSA::syncPush(const ThreadState& local, float localT) {
    std::lock_guard<std::mutex> lock(stateMutex);
    
    // Always track the coolest (most advanced) temperature among workers
    if (localT < this->temperature) {
        this->temperature = localT;
    }

    // Only update if local state is better than current global state
    if (local.energy < currentState.energy) {
        currentState.copyFrom(local);

        // Validity check (overlap, OOB, unrouted, power)
        if (local.curOverlap == 0 && local.curOOB == 0 && local.curUnrouted == 0 && local.curPowerPenalty == 0) {
            if (currentState.energy < bestState.energy) {
                bestState.copyFrom(currentState);
                bestGridWidth = grid->width;
                bestGridHeight = grid->height;
            }
        }
    }
}
