/**
 * @file CompactorMT.h
 * @brief Multi-threaded cooperative Simulated Annealing wrapper for CompactorSA.
 */
#pragma once
#include "optimizer/CompactorSA.h"
#include <vector>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

/**
 * @class CompactorMT
 * @brief Multithreaded wrapper for Simulated Annealing optimization.
 * 
 * Implements parallel simulated annealing using multiple worker threads
 * that periodically exchange state information to accelerate convergence.
 * Each worker maintains its own state and route cache for thread safety.
 */
class CompactorMT {
public:
    CompactorMT() = default;
    
    // Prevent copying and moving as the class manages threads and synchronization primitives
    CompactorMT(const CompactorMT&) = delete;
    CompactorMT& operator=(const CompactorMT&) = delete;
    CompactorMT(CompactorMT&&) = delete;
    CompactorMT& operator=(CompactorMT&&) = delete;

    /**
     * @brief Runs the optimizer in parallel using cooperative threads.
     * @param sa Main simulated annealing instance (modified in-place)
     * @param nthreads Number of worker threads to spawn
     * @param totalSteps Total optimization steps to perform across all threads
     * @param seed Base worker seed (-1 = random_device)
     */
    void runParallel(CompactorSA& sa, int nthreads, int totalSteps, int seed = -1);

    /**
     * @brief Checks if parallel optimization is currently running.
     * @return true if workers are active
     */
    [[nodiscard]] bool isRunning() const noexcept { 
        return isParallelRunning_.load(std::memory_order_acquire); 
    }
    
    /**
     * @brief Requests all worker threads to stop gracefully.
     */
    void stop() noexcept { 
        requestAbort_.store(true, std::memory_order_release); 
    }

    /**
     * @brief Clears any pending abort flag before launching a new parallel run.
     */
    void clearAbort() noexcept {
        requestAbort_.store(false, std::memory_order_release);
    }
    
    /**
     * @brief Stops workers and waits for all threads to complete.
     * @note This is a blocking call. Use when you need to ensure MT-SA has fully stopped.
     */
    void stopAndWait();

private:
    /**
     * @brief Worker thread function for parallel SA.
     * @param sa Shared SA instance (thread-safe access via syncPull/syncPush)
     * @param seed Random seed for this worker's RNG
     * @param stepsPerThread Number of optimization steps for this worker
     * @param local Thread-local state for this worker
     */
    void parallelWorker(CompactorSA& sa, int seed, int stepsPerThread, CompactorSA::ThreadState& local);

    std::atomic<bool> isParallelRunning_{false};
    std::atomic<bool> requestAbort_{false};
    int threadCount_ = 4;

    // Worker states: pre-allocated to avoid allocations during optimization
    std::vector<std::unique_ptr<CompactorSA::ThreadState>> workerStates_;

    // Thread management
    std::vector<std::thread> workerThreads_;
    std::mutex threadManagementMutex_;

    // Constants for tuning
    static constexpr int SYNC_INTERVAL = 100;        ///< Steps between state synchronization
    static constexpr size_t ROUTE_CACHE_SIZE = 2048; ///< Per-thread route cache size
};
