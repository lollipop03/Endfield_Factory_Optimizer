/**
 * @file CompactorMT.cpp
 * @brief Multi-threaded Simulated Annealing implementation
 * 
 * Implements parallel SA based on Vales et al. (2003) with independent
 * threads and periodic state exchange for diversity maintenance.
 */

#include "CompactorMT.h"
#include "../Core/Debug.h"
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
    
    // Preserve existing best state (even if marked stale), or save current state if valid
    // (Don't unconditionally clear - we may already have a loaded solution from previous run)
    // NOTE: Don't call sa.refreshState() here if currentState was just restored from bestState
    // because refreshState() recalculates routing which is non-deterministic and will destroy
    // the loaded solution. The caller (HeadlessRunner) should ensure currentState is in sync.
    sa.refreshState();
    if (sa.bestState.nodes.empty() || sa.currentState.energy < sa.bestState.energy) {
        sa.bestState = sa.currentState;
    }
    
    if (sa.currentState.isValid()) {
        bool updateValid = sa.bestValidState.nodes.empty();
        if (!updateValid) {
            int curArea = sa.currentState.gridW * sa.currentState.gridH;
            int bestArea = sa.bestValidState.gridW * sa.bestValidState.gridH;
            if (curArea < bestArea || (curArea == bestArea && sa.currentState.energy < sa.bestValidState.energy)) {
                updateValid = true;
            }
        }
        if (updateValid) sa.bestValidState = sa.currentState;
    }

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
    
    // Restore best state to current state (matches single-SA behavior)
    sa.stopAndRestoreBest();
    
    // Also restore grid dimensions from bestValidState (critical for GUI/CLI consistency)
    if (sa.grid && sa.hasBestValidState() && sa.bestValidState.gridW > 0 && sa.bestValidState.gridH > 0) {
        sa.grid->width = sa.bestValidState.gridW;
        sa.grid->height = sa.bestValidState.gridH;
        DEBUG_LOG("MT-SA", "Restored grid dimensions to " << sa.bestValidState.gridW << "x" << sa.bestValidState.gridH);
    }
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
            const int64_t preEnergy = local.energy;
            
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
        // Note: local state is already being read by getLatestNodes, which holds workerStatesMutex
        // We don't need to lock here because workerStates[i] IS local, passed by reference
        // The mutex in getLatestNodes protects the read from concurrent modifications
        sa.syncPush(local, localT);
    }
}
