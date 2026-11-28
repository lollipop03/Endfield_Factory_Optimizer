/**
 * @file CompactorMT.cpp
 * @brief Multi-threaded Simulated Annealing implementation
 * 
 * Implements parallel SA based on Vales et al. (2003) with independent
 * threads and periodic state exchange for diversity maintenance.
 */

#include "optimizer/CompactorMT.h"
#include "core/Debug.h"
#include <algorithm>
#include <cmath>
#include <thread>
#include <random>

void CompactorMT::runParallel(CompactorSA& sa, int nthreads, int totalSteps) {
    if (!sa.nets || !sa.grid) {
        return; // Invalid state, cannot run
    }
    
    if (isParallelRunning.exchange(true, std::memory_order_acq_rel)) {
        return; // Already running
    }

    if (requestAbort.load(std::memory_order_acquire)) {
        isParallelRunning.store(false, std::memory_order_release);
        return;
    }

    // hardware_concurrency() can return 0; ensure we have a valid upper bound
    const int maxThreads = std::max(1u, std::thread::hardware_concurrency());
    threadCount = std::clamp(nthreads, 1, maxThreads);

    // Initialize state, snapshot, and best states atomically under stateMutex
    sa.prepareParallelRun();

    // Pre-allocate worker states (avoids allocation during optimization)
    workerStates.clear();
    workerStates.reserve(threadCount);
    for (int i = 0; i < threadCount; ++i) {
        auto state = std::make_unique<CompactorSA::ThreadState>();
        float initT = 0.0f;
        sa.syncPull(*state, initT);
        workerStates.push_back(std::move(state));
    }

    // Spawn worker threads and store them for management
    {
        std::lock_guard<std::mutex> lock(threadManagementMutex);
        workerThreads.clear();
        workerThreads.reserve(threadCount);
        
        std::random_device rd;
        const int stepsPerThread = std::max(1, (totalSteps + threadCount - 1) / threadCount);
        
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
    
    // Workers might have found better states after their last syncPush, 
    // but they used syncPush right before exiting their loops, so global bestState and bestValidState are accurate.
    
#ifdef DEBUG_OUTPUT
    if (sa.bestState.nodes.empty()) {
        DEBUG_LOG("MT-SA", "WARNING: MT-SA completed but no best state exists!");
    } else {
        DEBUG_LOG("MT-SA", "MT-SA completed with best state | Energy: " << sa.bestState.energy
                  << " | Valid: " << (sa.hasBestValidState() ? "yes" : "no"));
    }
#endif
    
    // Restore best state and grid dimensions atomically before signaling completion
    sa.stopAndRestoreBest();
    requestAbort.store(false, std::memory_order_release);
    isParallelRunning.store(false, std::memory_order_release);
}

void CompactorMT::stopAndWait() {
    // Request stop
    requestAbort.store(true, std::memory_order_release);
    
    // Wait for threads to finish
    std::lock_guard<std::mutex> lock(threadManagementMutex);
    for (auto& t : workerThreads) {
        if (t.joinable()) {
            t.join();
        }
    }
    workerThreads.clear();
}

void CompactorMT::getLatestNodes(const CompactorSA& sa, std::vector<FacilityNode>& outNodes) const {
    // Always read from the main SA state, which is properly synchronized via syncPush/syncPull
    // Workers push their improvements to sa.currentState/bestState with proper locking
    // We don't need to read workerStates directly - they're just thread-local workspace
    sa.getLatestNodes(outNodes);
}

void CompactorMT::parallelWorker(CompactorSA& sa, int seed, int stepsPerThread, CompactorSA::ThreadState& local) {
    std::mt19937 localRng(seed);
    float localT;
    RouteCache localRouteCache(ROUTE_CACHE_SIZE);

    // Initial state pull from main SA
    sa.syncPull(local, localT);

    // Distributed cooling: N threads advance N total steps per per-thread step, so cool by r^N per step
    const float kthread = std::pow(sa.config.coolingRate, static_cast<float>(threadCount));

    int stepsCompleted = 0;
    
    while (!requestAbort.load(std::memory_order_acquire) && stepsCompleted < stepsPerThread) {
        // Periodic synchronization with main SA state
        if (stepsCompleted % SYNC_INTERVAL == 0) {
            sa.syncPull(local, localT);
            if (localT < sa.config.minTemperature) {
                break; // Temperature too low, stop
            }
        }

        // Inner optimization loop (batch of moves before next sync)
        int uncooledSteps = 0;
        for (int r = 0; r < SYNC_INTERVAL && stepsCompleted < stepsPerThread && !requestAbort.load(std::memory_order_relaxed); ++r) {
            const int64_t preEnergy = local.energy;
            const bool wasValid = local.isValid();
            
            // Perform local perturbation
            sa.perturbLocal(local, localT, localRng, &localRouteCache);
            
            // Apply local cooling approximation within the batch
            localT *= kthread;
            
            ++stepsCompleted;
            ++uncooledSteps;
            sa.iterationCount.fetch_add(1, std::memory_order_relaxed);

            // Push improvements or newly-found valid states to global state
            if (local.energy < preEnergy || (!wasValid && local.isValid())) {
                sa.syncPush(local, uncooledSteps);
                uncooledSteps = 0;
            }
        }
        
        // Sync final state and any remaining cooling steps after batch
        sa.syncPush(local, uncooledSteps);
    }
}
