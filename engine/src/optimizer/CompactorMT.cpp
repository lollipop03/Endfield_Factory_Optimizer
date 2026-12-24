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

void CompactorMT::runParallel(CompactorSA& sa, int nthreads, int totalSteps, int seed) {
    if (!sa.nets || !sa.grid) {
        return; // Invalid state, cannot run
    }
    
    if (isParallelRunning_.exchange(true, std::memory_order_acq_rel)) {
        return; // Already running
    }

    if (requestAbort_.load(std::memory_order_acquire)) {
        isParallelRunning_.store(false, std::memory_order_release);
        return;
    }

    // hardware_concurrency() can return 0; ensure we have a valid upper bound
    const int maxThreads = std::max(1u, std::thread::hardware_concurrency());
    threadCount_ = std::clamp(nthreads, 1, maxThreads);

    // Initialize state, snapshot, and best states atomically under stateMutex_
    sa.prepareParallelRun();

    // Pre-allocate worker states (avoids allocation during optimization)
    workerStates_.clear();
    workerStates_.reserve(threadCount_);
    for (int i = 0; i < threadCount_; ++i) {
        auto state = std::make_unique<CompactorSA::ThreadState>();
        float initT = 0.0f;
        sa.syncPull(*state, initT);
        workerStates_.push_back(std::move(state));
    }

    // Run worker 0 on the calling thread and spawn N-1 extra threads so N-thread MT-SA
    // consumes exactly N threads (critical for bounded Emscripten pthread pools).
    const int stepsPerThread = std::max(1, (totalSteps + threadCount_ - 1) / threadCount_);
    int worker0Seed = 0;
    bool runWorker0 = false;
    {
        std::lock_guard<std::mutex> lock(threadManagementMutex_);
        workerThreads_.clear();

        if (!requestAbort_.load(std::memory_order_acquire)) {
            std::random_device rd;
            const int baseSeed = (seed >= 0) ? seed : static_cast<int>(rd());
            worker0Seed = baseSeed;
            runWorker0 = true;

            if (threadCount_ > 1) {
                workerThreads_.reserve(static_cast<size_t>(threadCount_ - 1));
                for (int i = 1; i < threadCount_; ++i) {
                    const int seed = baseSeed + i; // Unique seed per thread
                    workerThreads_.emplace_back(
                        &CompactorMT::parallelWorker,
                        this,
                        std::ref(sa),
                        seed,
                        stepsPerThread,
                        std::ref(*workerStates_[i])
                    );
                }
            }
        }
    }

    if (runWorker0) {
        parallelWorker(sa, worker0Seed, stepsPerThread, *workerStates_[0]);
    }

    // Wait for all workers to complete
    {
        std::lock_guard<std::mutex> lock(threadManagementMutex_);
        for (auto& t : workerThreads_) {
            if (t.joinable()) {
                t.join();
            }
        }
        workerThreads_.clear();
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
    requestAbort_.store(false, std::memory_order_release);
    isParallelRunning_.store(false, std::memory_order_release);
}

void CompactorMT::stopAndWait() {
    // Request stop
    requestAbort_.store(true, std::memory_order_release);
    
    // Wait for threads to finish
    std::lock_guard<std::mutex> lock(threadManagementMutex_);
    for (auto& t : workerThreads_) {
        if (t.joinable()) {
            t.join();
        }
    }
    workerThreads_.clear();
}

void CompactorMT::parallelWorker(CompactorSA& sa, int seed, int stepsPerThread, CompactorSA::ThreadState& local) {
    std::mt19937 localRng(seed);
    float localT;

    // Initial state pull from main SA (uses thread-local IncrementalRoutingState inside local)
    sa.syncPull(local, localT);

    // Distributed cooling: N threads advance N total steps per per-thread step, so cool by r^N per step
    const float kthread = std::pow(sa.config.coolingRate, static_cast<float>(threadCount_));

    int stepsCompleted = 0;
    
    while (!requestAbort_.load(std::memory_order_acquire) && stepsCompleted < stepsPerThread) {
        // Periodic synchronization with main SA state
        if (stepsCompleted % SYNC_INTERVAL == 0) {
            sa.syncPull(local, localT);
            if (localT < sa.config.minTemperature) {
                break; // Temperature too low, stop
            }
        }

        // Inner optimization loop (batch of moves before next sync)
        int uncooledSteps = 0;
        for (int r = 0; r < SYNC_INTERVAL && stepsCompleted < stepsPerThread && !requestAbort_.load(std::memory_order_relaxed); ++r) {
            const int64_t preEnergy = local.energy;
            const bool wasValid = local.isValid();
            
            // Perform local perturbation using thread-local IncrementalRoutingState
            sa.perturbLocal(local, localT, localRng, nullptr, /*syncRoutingOut=*/false);
            
            // Apply local cooling approximation within the batch
            localT *= kthread;
            
            ++stepsCompleted;
            ++uncooledSteps;
            sa.iterationCount.fetch_add(1, std::memory_order_relaxed);

            // Push improvements or newly-found valid states to global state
            if (local.energy < preEnergy || (!wasValid && local.isValid())) {
                if (local.incRouter.isInitialized()) {
                    local.routing = local.incRouter.routes();
                }
                sa.syncPush(local, uncooledSteps);
                uncooledSteps = 0;
            }
        }
        
        // Sync final state and any remaining cooling steps after batch
        if (local.incRouter.isInitialized()) {
            local.routing = local.incRouter.routes();
        }
        sa.syncPush(local, uncooledSteps);
    }
}
