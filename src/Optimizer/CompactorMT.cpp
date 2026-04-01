#include "CompactorMT.h"
#include <algorithm>
#include <cmath>
#include <thread>

void CompactorMT::runParallel(CompactorSA& sa, int nthreads, int totalSteps) {
    if (!sa.nets || !sa.grid) return;
    if (isParallelRunning) return;

    threadCount = std::max(1, nthreads);
    isParallelRunning = true;
    requestAbort = false;
    
    // Initialize state for parallel run
    sa.temperature = sa.config.initialTemp;
    sa.iterationCount = 0;
    sa.bestState.clear();

    sa.refreshState();

    workerStates.clear();
    for (int i = 0; i < threadCount; i++) {
        auto state = std::make_unique<CompactorSA::ThreadState>();
        state->copyFrom(sa.currentState);
        workerStates.push_back(std::move(state));
    }

    std::vector<std::thread> workers;
    for (int i = 0; i < threadCount; i++) {
        workers.emplace_back(&CompactorMT::parallelWorker, this, std::ref(sa), (int)std::random_device{}() + i, totalSteps / threadCount, std::ref(*workerStates[i]));
    }

    for (auto& t : workers) {
        if (t.joinable()) t.join();
    }

    isParallelRunning = false;
    sa.refreshState(); // Final refresh to sync UI members
}

void CompactorMT::getLatestNodes(const CompactorSA& sa, std::vector<FacilityNode>& outNodes) const {
    if (isParallelRunning) {
        const CompactorSA::ThreadState* bestActive = nullptr;
        float minEnergy = 1e18f;

        for (const auto& ws : workerStates) {
            if (ws && ws->energy < minEnergy) {
                minEnergy = ws->energy;
                bestActive = ws.get();
            }
        }

        // We can't safely compare with sa.currentState.energy without a mutex,
        // so we just return the best active if found, or fallback to sa.getLatestNodes.
        if (bestActive) {
            outNodes = bestActive->nodes;
            return;
        }
    }
    sa.getLatestNodes(outNodes);
}

void CompactorMT::parallelWorker(CompactorSA& sa, int seed, int stepsPerThread, CompactorSA::ThreadState& local) {
    std::mt19937 localRng(seed);
    float localT;
    RouteCache localRouteCache(2048);

    sa.syncPull(local, localT);

    float kthread = std::pow(sa.config.coolingRate, 1.0 / threadCount);

    int stepsCompleted = 0;
    while (!requestAbort && stepsCompleted < stepsPerThread) {
        // Periodic Sync-Pull
        if (stepsCompleted % 100 == 0) {
            sa.syncPull(local, localT);
            if (localT < sa.config.minTemperature) break;
        }

        // Inner moves
        for (int r = 0; r < 100 && stepsCompleted < stepsPerThread; r++) {
            float preEnergy = local.energy;
            sa.perturbLocal(local, localT, localRng, &localRouteCache);
            
            // Distributed cooling per step across threads (alpha^(1/k))
            localT *= kthread; 
            
            stepsCompleted++;
            sa.iterationCount++;

            if (local.energy < preEnergy) {
                // Potential improvement, sync-push state AND progress
                sa.syncPush(local, localT);
            }
        }
        
        // Sync final cooling progress for the block to global temperature
        sa.syncPush(local, localT);

        // Adaptive cooling sync
        // Note: in parallel SA, global T cooling is usually handled by workers collectively
        // but here we just follow the syncPull temperature.
    }
}
