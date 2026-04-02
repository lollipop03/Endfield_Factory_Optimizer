#include "CompactorMT.h"
#include <algorithm>
#include <cmath>
#include <thread>
#include <random>

void CompactorMT::runParallel(CompactorSA& sa, int nthreads, int totalSteps) {
    if (!sa.nets || !sa.grid) {
        return; // Invalid state, cannot run
    }
    
    if (isParallelRunning.load(std::memory_order_relaxed)) {
        return; // Already running
    }

    // hardware_concurrency() can return 0; ensure we have a valid upper bound
    const int maxThreads = std::max(1u, std::thread::hardware_concurrency());
    threadCount = std::clamp(nthreads, 1, maxThreads);
    isParallelRunning.store(true, std::memory_order_relaxed);
    requestAbort.store(false, std::memory_order_relaxed);
    
    // Initialize state for parallel run
    sa.temperature = sa.config.initialTemp;
    sa.iterationCount.store(0, std::memory_order_relaxed);
    sa.bestState.clear();
    sa.refreshState();

    // Pre-allocate worker states (avoids allocation during optimization)
    workerStates.clear();
    workerStates.reserve(threadCount);
    for (int i = 0; i < threadCount; ++i) {
        auto state = std::make_unique<CompactorSA::ThreadState>();
        state->copyFrom(sa.currentState);
        workerStates.push_back(std::move(state));
    }

    // Spawn worker threads and store them for management
    {
        std::lock_guard<std::mutex> lock(threadManagementMutex);
        workerThreads.clear();
        workerThreads.reserve(threadCount);
        
        std::random_device rd;
        const int stepsPerThread = totalSteps / threadCount;
        
        for (int i = 0; i < threadCount; ++i) {
            const int seed = static_cast<int>(rd()) + i; // Unique seed per thread
            workerThreads.emplace_back(
                &CompactorMT::parallelWorker,
                this,
                std::ref(sa),
                seed,
                stepsPerThread,
                std::ref(*workerStates[i])
            );
        }
    }

    // Wait for all workers to complete
    {
        std::lock_guard<std::mutex> lock(threadManagementMutex);
        for (auto& t : workerThreads) {
            if (t.joinable()) {
                t.join();
            }
        }
        workerThreads.clear();
    }

    isParallelRunning.store(false, std::memory_order_relaxed);
    sa.refreshState(); // Final refresh to sync UI members
}

void CompactorMT::stopAndWait() {
    // Request stop
    requestAbort.store(true, std::memory_order_relaxed);
    
    // Wait for threads to finish
    std::lock_guard<std::mutex> lock(threadManagementMutex);
    for (auto& t : workerThreads) {
        if (t.joinable()) {
            t.join();
        }
    }
    workerThreads.clear();
    
    // Ensure flag is cleared
    isParallelRunning.store(false, std::memory_order_relaxed);
}

void CompactorMT::getLatestNodes(const CompactorSA& sa, std::vector<FacilityNode>& outNodes) const {
    if (!isParallelRunning.load(std::memory_order_relaxed)) {
        // Not running, use main SA state
        sa.getLatestNodes(outNodes);
        return;
    }
    
    // Find best worker and copy its nodes atomically
    {
        std::lock_guard<std::mutex> lock(workerStatesMutex);
        
        const CompactorSA::ThreadState* bestActive = nullptr;
        int64_t minEnergy = std::numeric_limits<int64_t>::max();

        for (const auto& ws : workerStates) {
            if (ws && ws->energy < minEnergy) {
                minEnergy = ws->energy;
                bestActive = ws.get();
            }
        }

        if (bestActive) {
            outNodes = bestActive->nodes;
            return;
        }
    }
    
    // Fallback to main SA state if no worker found
    sa.getLatestNodes(outNodes);
}

void CompactorMT::parallelWorker(CompactorSA& sa, int seed, int stepsPerThread, CompactorSA::ThreadState& local) {
    std::mt19937 localRng(seed);
    float localT;
    RouteCache localRouteCache(ROUTE_CACHE_SIZE);

    // Initial state pull from main SA
    sa.syncPull(local, localT);

    // Distributed cooling: each thread applies cooling^(1/nthreads) per step
    const float kthread = std::pow(sa.config.coolingRate, 1.0f / threadCount);

    int stepsCompleted = 0;
    
    while (!requestAbort.load(std::memory_order_relaxed) && stepsCompleted < stepsPerThread) {
        // Periodic synchronization with main SA state
        if (stepsCompleted % SYNC_INTERVAL == 0) {
            sa.syncPull(local, localT);
            if (localT < sa.config.minTemperature) {
                break; // Temperature too low, stop
            }
        }

        // Inner optimization loop (batch of moves before next sync)
        for (int r = 0; r < SYNC_INTERVAL && stepsCompleted < stepsPerThread; ++r) {
            const float preEnergy = local.energy;
            
            // Perform local perturbation
            sa.perturbLocal(local, localT, localRng, &localRouteCache);
            
            // Apply distributed cooling
            localT *= kthread;
            
            ++stepsCompleted;
            sa.iterationCount.fetch_add(1, std::memory_order_relaxed);

            // If we found improvement, push it to global state
            if (local.energy < preEnergy) {
                sa.syncPush(local, localT);
            }
        }
        
        // Sync final state after batch
        sa.syncPush(local, localT);
    }
}
