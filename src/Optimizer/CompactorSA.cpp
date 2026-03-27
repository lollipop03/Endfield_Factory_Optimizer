/** 
 * @file CompactorSA.cpp - Simulated Annealing core optimization loop. 
 * MT-SA strategy adapted from: 
 * Vales et al. (2003), "A parallel optimization approach for controlling 
 * allele diversity in conservation schemes," Mathematical Biosciences.
 */
#include "CompactorSA.h"
#include "Router.h"
#include <algorithm>
#include <cmath>
#include <random>
#include <set>
#include <thread>
#include <utility>

void CompactorSA::init(const std::vector<FacilityNode>& n, const std::vector<LogicNet>& ne, FixedOutlineGrid& g) {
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
    bestState = currentState;
    bestValidState.clear();
    bestValidGridWidth = -1;
    bestValidGridHeight = -1;
    iterationCount = 0;
    temperature = config.initialTemp;
    isRunning = false;
}

void CompactorSA::getLatestNodes(std::vector<FacilityNode>& outNodes) const {
    if (isParallelRunning) {
        std::lock_guard<std::mutex> wlock(workerMutex);
        const ThreadState* bestActive = nullptr;
        float minEnergy = 1e18f;

        for (const auto* ws : activeWorkerStates) {
            if (ws && ws->energy < minEnergy) {
                minEnergy = ws->energy;
                bestActive = ws;
            }
        }

        if (bestActive && minEnergy < currentState.energy) {
            outNodes = bestActive->nodes;
            return;
        }
    }
    std::lock_guard<std::mutex> lock(stateMutex);
    outNodes = currentState.nodes;
}

void CompactorSA::start() {
    isRunning = true;
    iterationCount = 0;
    bestValidState.clear();
    bestValidGridWidth = grid ? grid->width : -1;
    bestValidGridHeight = grid ? grid->height : -1;

    // If initial is already valid, save it
    refreshState();
    if (currentState.curOverlap == 0 && currentState.curOOB == 0 && currentState.curConn == 0 && currentState.curUnrouted == 0 && currentState.curPowerPenalty == 0) {
        bestValidState = currentState;
        bestValidGridWidth = grid ? grid->width : -1;
        bestValidGridHeight = grid ? grid->height : -1;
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
    bestState = currentState;
    bestValidState.clear();
    bestValidGridWidth = -1;
    bestValidGridHeight = -1;
    snapshotState.clear();
}

void CompactorSA::restoreSnapshot() {
    isRunning = false;
    if (!snapshotState.empty()) {
        currentState.nodes = snapshotState;
        
        refreshState();
        bestState = currentState;
        iterationCount = 0;
    }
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

float CompactorSA::calcConnectionPenalty() const {
    float violations = 0.0f;
    for (const auto& netP : mappedNetIndices) {
        const auto& a = currentState.nodes[netP.first];
        const auto& b = currentState.nodes[netP.second];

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
        float fx = n.centerX();
        float fy = n.centerY();

        for (const auto* p : pylons) {
            float px = p->centerX();
            float py = p->centerY();

            if (std::abs(fx - px) <= PYLON_RANGE && std::abs(fy - py) <= PYLON_RANGE) {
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

void CompactorSA::refreshState() {
    currentState.curWireLen = calcWireLength();
    currentState.curOverlap = calcOverlapArea();
    currentState.curOOB = grid ? grid->calcOutOfBoundsPenalty(currentState.nodes) : 0.0f;
    currentState.curConn = calcConnectionPenalty();
    currentState.curPowerPenalty = calcPowerPenalty();
    
    recalculateNetMetrics(currentState.curUnrouted, currentState.curBends, currentState.curIntersections);
    
    currentState.energy = config.alpha * currentState.curWireLen + config.beta * currentState.curOverlap + config.gamma * currentState.curOOB + config.delta * currentState.curConn + 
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
    if (!bestValidState.nodes.empty()) {
        currentState = bestValidState;
    } else {
        currentState = bestState;
    }
    isRunning = false;
}

void CompactorSA::perturbRandom() {
    ThreadState ts;
    static_cast<LayoutState&>(ts) = currentState;

    perturbLocal(ts, temperature, rng_);

    currentState = ts;

    if (currentState.energy < bestState.energy) {
        bestState = currentState;
    }

    if (currentState.curOverlap == 0 && currentState.curOOB == 0 && currentState.curUnrouted == 0 && currentState.curPowerPenalty == 0) {
        if (currentState.energy < bestValidState.energy) {
            bestValidState = currentState;
            bestValidGridWidth = grid->width;
            bestValidGridHeight = grid->height;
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
    
    float nextConn = 0; // Simplified or redundant if unrouted handles it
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

    float nextEnergy = config.alpha * nextWireLen + config.beta * nextOverlap + config.gamma * nextOOB + config.delta * nextConn + 
                       config.epsilon * (float)nextUnrouted + config.zeta * nextBends + config.eta * nextIntersects +
                       config.theta * nextPower;

    float deltaE = nextEnergy - state.energy;
    std::uniform_real_distribution<float> prob(0.0f, 1.0f);

    if (deltaE <= 0 || prob(localRng) < std::exp(-deltaE / T)) {
        state.energy = nextEnergy;
        state.curOverlap = nextOverlap;
        state.curOOB = nextOOB;
        state.curWireLen = nextWireLen;
        state.curConn = nextConn;
        state.curUnrouted = nextUnrouted;
        state.curBends = nextBends;
        state.curIntersections = nextIntersects;
        state.curPowerPenalty = nextPower;
    } else {
        state.nodes[idxA] = oldNodeA;
        if (action == 0 && idxA != idxB) state.nodes[idxB] = oldNodeB;
    }
}

void CompactorSA::runParallel(int nthreads, int totalSteps) {
    if (!nets || !grid) return;
    if (isParallelRunning) return;

    threadCount = std::max(1, nthreads);
    isParallelRunning = true;
    requestAbort = false;
    
    refreshState();

    {
        std::lock_guard<std::mutex> lock(workerMutex);
        activeWorkerStates.clear();
    }

    std::vector<std::thread> workers;
    for (int i = 0; i < threadCount; i++) {
        workers.emplace_back(&CompactorSA::parallelWorker, this, (int)std::random_device{}() + i, totalSteps / threadCount);
    }

    for (auto& t : workers) {
        if (t.joinable()) t.join();
    }

    isParallelRunning = false;
    refreshState(); // Final refresh to sync UI members
}

void CompactorSA::parallelWorker(int seed, int stepsPerThread) {
    std::mt19937 localRng(seed);
    ThreadState local;
    
    {
        std::lock_guard<std::mutex> wlock(workerMutex);
        activeWorkerStates.push_back(&local);
    }

    float localT;

    {
        std::lock_guard<std::mutex> lock(stateMutex);
        static_cast<LayoutState&>(local) = currentState;
        localT = temperature;
    }

    float kthread = std::pow(config.coolingRate, 1.0 / threadCount);

    int stepsCompleted = 0;
    while (!requestAbort && stepsCompleted < stepsPerThread) {
        // Sync-Pull
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (currentState.energy < local.energy - 0.001f) {
                static_cast<LayoutState&>(local) = currentState;
            }
            temperature *= kthread;
            localT = temperature;
            if (localT < config.minTemperature) break;
        }

        // Inner moves
        for (int r = 0; r < 100 && stepsCompleted < stepsPerThread; r++) {
            float preEnergy = local.energy;
            perturbLocal(local, localT, localRng);
            stepsCompleted++;
            iterationCount++;

            if (local.energy < preEnergy) {
                // Potential improvement, sync-push
                std::lock_guard<std::mutex> lock(stateMutex);
                if (local.energy < currentState.energy) {
                    currentState = local;

                    if (currentState.energy < bestState.energy) {
                        bestState = currentState;
                    }
                    if (local.curOverlap == 0 && local.curOOB == 0 && local.curUnrouted == 0 && local.curPowerPenalty == 0) {
                        if (currentState.energy < bestValidState.energy) {
                            bestValidState = currentState;
                            bestValidGridWidth = grid->width;
                            bestValidGridHeight = grid->height;
                        }
                    }
                }
            }
        }
    }
}

void CompactorSA::undoPerturb(int nodeIdx, int oldX, int oldY, int oldRot) {
    if (nodeIdx >= 0 && nodeIdx < (int)currentState.nodes.size()) {
        currentState.nodes[nodeIdx].x = oldX;
        currentState.nodes[nodeIdx].y = oldY;
        currentState.nodes[nodeIdx].rotation = oldRot;
    }
}
