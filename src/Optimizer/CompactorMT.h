#pragma once
#include "CompactorSA.h"
#include <vector>
#include <atomic>
#include <memory>

/**
 * @class CompactorMT
 * @brief Multithreaded wrapper for Simulated Annealing optimization.
 */
class CompactorMT {
public:
    CompactorMT() = default;

    /** @brief Runs the optimizer in parallel using cooperative threads. */
    void runParallel(CompactorSA& sa, int nthreads, int totalSteps);

    bool isRunning() const { return isParallelRunning; }
    void stop() { requestAbort = true; }

    /** @brief Thread-safe retrieval of the best nodes from active workers or global state. */
    void getLatestNodes(const CompactorSA& sa, std::vector<FacilityNode>& outNodes) const;

private:
    void parallelWorker(CompactorSA& sa, int seed, int stepsPerThread, CompactorSA::ThreadState& local);

    mutable std::atomic<bool> isParallelRunning{false};
    mutable std::atomic<bool> requestAbort{false};
    int threadCount = 4;

    std::vector<std::unique_ptr<CompactorSA::ThreadState>> workerStates;
};
