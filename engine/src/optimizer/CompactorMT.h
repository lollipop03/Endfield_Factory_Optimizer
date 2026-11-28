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
     */
    void runParallel(CompactorSA& sa, int nthreads, int totalSteps);

    /**
     * @brief Checks if parallel optimization is currently running.
     * @return true if workers are active
     */
    [[nodiscard]] bool isRunning() const noexcept { 
        return isParallelRunning.load(std::memory_order_acquire); 
    }
    
    /**
     * @brief Requests all worker threads to stop gracefully.
     */
    void stop() noexcept { 
        requestAbort.store(true, std::memory_order_release); 
    }

    /**
     * @brief Clears any pending abort flag before launching a new parallel run.
     */
    void clearAbort() noexcept {
        requestAbort.store(false, std::memory_order_release);
    }
    
    /**
     * @brief Stops workers and waits for all threads to complete.
     * @note This is a blocking call. Use when you need to ensure MT-SA has fully stopped.
     */
    void stopAndWait();

    /**
     * @brief Thread-safe retrieval of best nodes from active workers.
     * @param sa Main SA instance for fallback
     * @param outNodes Output vector to receive node data
     */
    void getLatestNodes(const CompactorSA& sa, std::vector<FacilityNode>& outNodes) const;

private:
    /**
     * @brief Worker thread function for parallel SA.
     * @param sa Shared SA instance (thread-safe access via syncPull/syncPush)
     * @param seed Random seed for this worker's RNG
     * @param stepsPerThread Number of optimization steps for this worker
     * @param local Thread-local state for this worker
     */
    void parallelWorker(CompactorSA& sa, int seed, int stepsPerThread, CompactorSA::ThreadState& local);

    std::atomic<bool> isParallelRunning{false};
    std::atomic<bool> requestAbort{false};
    int threadCount = 4;

    // Worker states: pre-allocated to avoid allocations during optimization
    std::vector<std::unique_ptr<CompactorSA::ThreadState>> workerStates;
    mutable std::mutex workerStatesMutex;  ///< Protects concurrent access to workerStates
    
    // Thread management
    std::vector<std::thread> workerThreads;
    std::mutex threadManagementMutex;
    
    // Constants for tuning
    static constexpr int SYNC_INTERVAL = 100;      ///< Steps between state synchronization
    static constexpr size_t ROUTE_CACHE_SIZE = 2048; ///< Per-thread route cache size
};
