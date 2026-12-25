/** @file StateHelpers.h - Shared defaults, optimizer session, and state management utilities for CLI and GUI. */
#pragma once

#include "optimizer/CompactorSA.h"
#include "optimizer/CompactorMT.h"
#include "optimizer/FixedOutlineGrid.h"
#include "core/BlueprintParser.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

/**
 * @namespace OptimizerHelpers
 * @brief Shared hyperparameter defaults, session orchestration, and state helpers used by both CLI and GUI.
 */
namespace OptimizerHelpers {

/**
 * @namespace Defaults
 * @brief Canonical hyperparameter defaults and valid ranges (matching GUI intent) shared by CLI and GUI.
 */
namespace Defaults {
    // Grid bounds
    inline constexpr int GRID_WIDTH = FixedOutlineGrid::DEFAULT_DIMENSION;
    inline constexpr int GRID_HEIGHT = FixedOutlineGrid::DEFAULT_DIMENSION;
    inline constexpr int GUI_MIN_GRID_SIZE = 10;
    inline constexpr int GUI_MAX_GRID_SIZE = 100;
    inline constexpr int AUTO_SHRINK_MIN_GRID_SIZE = 5;
    inline constexpr int AUTO_SHRINK_ALTERNATION_PERIOD = 200;
    inline constexpr int LP_IN_PROGRESS_COOLDOWN = 200;

    // Simulated Annealing hyperparameters (GUI source of truth)
    inline constexpr float INITIAL_TEMP = 5.0f;
    inline constexpr float MIN_INITIAL_TEMP = 1.0f;
    inline constexpr float MAX_INITIAL_TEMP = 100.0f;
    inline constexpr float GUI_MAX_INITIAL_TEMP = 10.0f;

    inline constexpr float COOLING_RATE = 0.9995f;
    inline constexpr float MIN_COOLING_RATE = 0.9990f;
    inline constexpr float MAX_COOLING_RATE = 0.99999f;

    inline constexpr float MIN_TEMPERATURE = 0.001f;

    // Execution parameters
    inline constexpr int STEPS_PER_FRAME = 50;
    inline constexpr int MIN_STEPS_PER_FRAME = 1;
    inline constexpr int MAX_STEPS_PER_FRAME = 500;

    inline constexpr int DEFAULT_GUI_THREADS = 4;
    inline constexpr int MIN_GUI_THREADS = 1;
    inline constexpr int MAX_GUI_THREADS = 8;

    // 0 = run until cooled to minTemperature (ST-SA) or up to DEFAULT_MT_MAX_ITERATIONS (MT-SA)
    inline constexpr int DEFAULT_ITERATIONS = 0;
    inline constexpr int MIN_EXPLICIT_ITERATIONS = 100;
    inline constexpr int MAX_EXPLICIT_ITERATIONS = 100000000;
    inline constexpr int DEFAULT_MT_MAX_ITERATIONS = 1000000;

    // Feature flag defaults (matches GUI)
    inline constexpr bool AUTO_SHRINK = true;
    inline constexpr bool ENABLE_LP = true;
    inline constexpr bool ENABLE_DYNAMIC_PORTS = true;
    inline constexpr bool AUTO_MANAGE_PYLONS = false;

    // IO line length bounds
    inline constexpr int MIN_IO_LENGTH = 0;
    inline constexpr int MAX_IO_LENGTH = 80;
} // namespace Defaults

/**
 * @brief Summary of post-optimization finalization outcomes.
 */
struct FinishSummary {
    bool appliedBestValid = false;
    bool lpApplied = false;
    bool lpReverted = false;
    bool lpSkippedInvalid = false;
    int lpAreaSaved = 0;
    int lpLinesFolded = 0;
    int pylonsAdded = 0;
    int pylonsRemoved = 0;
};

/**
 * @brief Converts a CompactorSA layout state into serializable statistics
 * @param state The SA layout state containing nodes and metrics
 * @return Layout statistics structure for export
 */
[[nodiscard]] BlueprintParser::LayoutStats makeStatsFromState(const CompactorSA::LayoutState& state);

/**
 * @brief Attempts a single safe auto-shrink step on the grid (thread-safe with MT-SA).
 * @details Shrinks width or height by 1, validates the new state, and rolls back if invalid.
 *          Preference alternates by iteration to avoid biasing one axis.
 * @param sa Simulated annealing optimizer instance
 * @param grid Grid bounds to shrink
 * @param minGridSize Minimum allowed width/height (inclusive)
 * @param alternationPeriod Iteration period used to alternate preferred shrink axis
 * @return true if a shrink step was applied and kept, false otherwise
 */
bool tryAutoShrinkStep(CompactorSA& sa,
                       FixedOutlineGrid& grid,
                       int minGridSize = Defaults::AUTO_SHRINK_MIN_GRID_SIZE,
                       int alternationPeriod = Defaults::AUTO_SHRINK_ALTERNATION_PERIOD);

/**
 * @brief Creates optimizer state metadata for serialization to layout files
 * @param sa Simulated annealing optimizer instance
 * @return Metadata structure containing SA configuration and best state info
 */
[[nodiscard]] BlueprintParser::OptimizerStateMetadata makeOptimizerStateMetadata(const CompactorSA& sa);

/**
 * @brief Apply bestValidState to current state, restoring nodes, grid, and metrics
 * @details CORE LOGIC: Pure state transformation with no UI/console output.
 *          Used by both GUI (Apply button) and CLI (after optimization).
 *          Copies bestValidState to currentState and external nodes, ensuring full synchronization.
 * @param sa Simulated annealing optimizer instance
 * @param grid Grid bounds to update with bestValidState dimensions
 * @param nodes External node vector to update with bestValidState positions
 * @param nets Logic nets for routing recalculation (if enabled)
 * @param recalculateRouting If true, re-routes nets and syncs state; if false, just refreshes metrics
 * @param enableDynamicPorts Whether dynamic port selection is enabled for routing
 * @return true if bestValidState was successfully applied, false if no bestValidState exists
 */
bool applyBestValidState(CompactorSA& sa,
                         FixedOutlineGrid& grid,
                         std::vector<FacilityNode>& nodes,
                         std::vector<LogicNet>& nets,
                         bool recalculateRouting,
                         bool enableDynamicPorts);

/**
 * @brief Restore bestValidState from saved metadata (e.g., from loaded JSON)
 * @details CORE LOGIC: Pure state restoration with no UI/console output.
 *          Used by both CLI and GUI when loading saved layouts.
 *          Maps all fields from serialized metadata to SA's internal bestValidState.
 * @param sa Simulated annealing optimizer instance
 * @param savedState Metadata loaded from layout file
 * @return true if bestValidState was successfully restored, false if savedState is invalid
 */
bool restoreBestStateFromMetadata(CompactorSA& sa,
                                  const BlueprintParser::OptimizerStateMetadata& savedState);

/**
 * @class OptimizerSession
 * @brief Unified optimization session shared by CLI and GUI for identical behavior.
 *
 * Centralizes layout load/save, optimizer lifecycle (ST-SA & MT-SA), auto-shrink,
 * in-progress and post-optimization LP compaction, routing recalculation, and dynamic port write-back.
 */
class OptimizerSession {
public:
    std::vector<FacilityNode> nodes;
    std::vector<LogicNet> nets;
    FixedOutlineGrid grid{Defaults::GRID_WIDTH, Defaults::GRID_HEIGHT};
    IOLineConfig ioLineConfig;
    CompactorSA sa;
    CompactorMT mt;
    std::vector<RoutedNet> routedNets;

    bool routingDirty = true;
    bool autoShrink = Defaults::AUTO_SHRINK;
    bool enableLP = Defaults::ENABLE_LP;
    bool autoManagePylons = Defaults::AUTO_MANAGE_PYLONS;
    int threadCount = Defaults::DEFAULT_GUI_THREADS;
    int maxIterations = Defaults::DEFAULT_ITERATIONS;
    int randomSeed = -1;  // -1 = random; >=0 = deterministic ST seed / MT worker base seed
    int budgetMs = 0;     // 0 = unlimited; >0 = in-engine wall-clock SA budget (ms)
    std::string phase = "idle"; // idle | sa | finalize | done

    OptimizerSession();
    ~OptimizerSession();

    OptimizerSession(const OptimizerSession&) = delete;
    OptimizerSession& operator=(const OptimizerSession&) = delete;
    OptimizerSession(OptimizerSession&&) = delete;
    OptimizerSession& operator=(OptimizerSession&&) = delete;

    /** @brief Resets session to an empty layout with the given grid dimensions. */
    void initEmpty(int width = Defaults::GRID_WIDTH, int height = Defaults::GRID_HEIGHT);

    /**
     * @brief Loads a layout JSON file and restores IO config, grid, bestValidState, and routing.
     * @param path Input JSON path
     * @param gridWidthOverride Explicit grid width override (>0 to override saved grid)
     * @param gridHeightOverride Explicit grid height override (>0 to override saved grid)
     * @param northIOOverride Explicit North IO line length override (>=0 to override JSON)
     * @param westIOOverride Explicit West IO line length override (>=0 to override JSON)
     * @return true on success
     */
    bool loadLayout(const std::string& path,
                    int gridWidthOverride = -1,
                    int gridHeightOverride = -1,
                    int northIOOverride = -1,
                    int westIOOverride = -1,
                    int regionOverride = -1,
                    const std::array<bool, 4>* waterSidesOverride = nullptr);

    /** @brief Loads a layout from an in-memory JSON string with the same restore semantics as loadLayout(). */
    bool loadLayoutFromJson(const std::string& jsonText,
                            int gridWidthOverride = -1,
                            int gridHeightOverride = -1,
                            int northIOOverride = -1,
                            int westIOOverride = -1,
                            int regionOverride = -1,
                            const std::array<bool, 4>* waterSidesOverride = nullptr);

    /** @brief Re-routes, commits dynamic ports, syncs metadata, and builds export layout. */
    BlueprintParser::Layout buildExportLayout();

    /** @brief Re-routes, commits dynamic ports, syncs metadata, and writes layout JSON. */
    bool saveLayout(const std::string& path);

    /** @brief Re-routes, commits dynamic ports, syncs metadata, and serializes layout JSON to string. */
    bool saveLayoutToJson(std::string& outJson, int indent = 4);

    /** @brief Adds a new facility at grid coordinates (gx, gy), refreshes optimizer, and returns its ID. */
    int addFacility(const std::string& typeId, int gx, int gy);

    /** @brief Moves an existing facility by ID without invalidating best states. */
    bool moveFacility(int nodeId, int gx, int gy);

    /** @brief Rotates an existing facility by 90 degrees clockwise without invalidating best states. */
    bool rotateFacility(int nodeId);

    /** @brief Locks or unlocks a facility's position and rotation during SA/LP optimization. */
    bool setFacilityPinned(int nodeId, bool pinned);

    /** @brief Removes an existing facility and all attached nets, refreshing optimizer. */
    bool removeFacility(int nodeId);

    /** @brief Connects an output port on srcNodeId to an input port on dstNodeId. */
    bool addConnection(int srcNodeId, int srcPortIdx, int dstNodeId, int dstPortIdx);

    /** @brief Removes all connections attached to a specific node port. */
    bool removeConnectionsOnPort(int nodeId, int portIdx, bool isOutput);

    /** @brief Links a Wolong Conduit Inlet node to a Conduit Outlet node (1-to-1 underground link). */
    bool addConduitLink(int inletNodeId, int outletNodeId);

    /** @brief Removes any underground conduit links attached to the given node. */
    bool removeConduitLinksForNode(int nodeId);

    /** @brief Updates Valley IV North/West IO line lengths and refreshes optimizer when idle. */
    void setIOLineConfig(int northLen, int westLen);

    /** @brief Switches active region mode (Valley IV vs Wolong) and refreshes optimizer when idle. */
    void setRegionMode(RegionMode mode);

    /** @brief Updates Wolong exterior water sides and Depot Bus caps, refreshing optimizer when idle. */
    void setWolongConfig(const std::array<bool, 4>& waterSides,
                         int maxBusPorts = 1,
                         int maxBusSections = 12);

    /** @brief Returns whether multi-threaded MT-SA is supported in the current build target. */
    [[nodiscard]] static constexpr bool supportsParallel() noexcept {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
        return false;
#else
        return true;
#endif
    }

    /** @brief Recomputes uncached A* routing and syncs CompactorSA metrics. */
    void updateRoutes(bool force = false);

    /** @brief Writes successful dynamic port selections back into nets and re-routes once if changed. */
    bool commitRoutedPorts();

    /** @brief Re-initializes CompactorSA after interactive edits, optionally preserving best states. */
    void refreshOptimizer(bool clearBestStates = false);

    /** @brief Updates grid dimensions thread-safely and optionally reheats when running. */
    void setGridDimensions(int width, int height, bool reheatIfRunning = false);

    /** @brief Starts single-threaded SA with the given configuration. */
    void startSingleThread(const CompactorSA::SAConfig& cfg);

    /** @brief Starts multi-threaded SA on a managed worker coordinator thread. */
    void startParallel(const CompactorSA::SAConfig& cfg, int threads, int maxIter = Defaults::DEFAULT_ITERATIONS);

    [[nodiscard]] bool isSingleThreadRunning() const noexcept { return sa.isRunning; }
    [[nodiscard]] bool isParallelRunning() const noexcept;
    [[nodiscard]] bool isOptimizing() const noexcept { return isSingleThreadRunning() || isParallelRunning(); }
    [[nodiscard]] int progressPercent() const;

    /**
     * @brief Advances active ST-SA by up to batchSteps and performs auto-shrink for ST-SA / MT-SA.
     * @param batchSteps Steps per batch for ST-SA (ignored for MT-SA)
     * @param syncDisplayState If true, atomically copies latest nodes and routing for rendering
     * @return true if an auto-shrink step succeeded
     */
    bool stepOptimization(int batchSteps, bool syncDisplayState);

    /**
     * @brief Checks whether a running optimization has finished naturally and runs finishOptimization().
     * @param outSummary Optional output summary when finalization runs
     * @return true if finalization ran on this call
     */
    bool pollOptimizationFinished(FinishSummary* outSummary = nullptr);

    /** @brief Finalizes optimization: restores best state, auto-shrinks, applies LP, routes, and commits ports. */
    FinishSummary finishOptimization();

    /** @brief Manually aborts optimization without discarding current placement unless grid/validity requires restore. */
    void stopOptimization();

    /** @brief Applies bestValidState, updates routing once, and commits routed ports. */
    bool applyBestValid();

    /** @brief Resets nodes to initial state and refreshes routes. */
    void reset();

    /** @brief Restores the pre-optimization snapshot and refreshes routes. */
    void undo();

    /** @brief Stops both ST-SA and MT-SA and joins the coordinator thread. */
    void stopAndJoin();

private:
    void applyLoadedLayout(BlueprintParser::Layout&& layout,
                           int gridWidthOverride,
                           int gridHeightOverride,
                           int northIOOverride,
                           int westIOOverride,
                           int regionOverride = -1,
                           const std::array<bool, 4>* waterSidesOverride = nullptr);
    void preparePylonsBeforeStart();
    void applyLPAndFinalize(FinishSummary& summary);
    void updateBestStatesFromCurrent(bool syncSamePlacement);

    std::thread mtRunnerThread_;
    std::atomic<bool> mtLaunched_{false};
    bool wasRunning_ = false;
    int runPylonsAdded_ = 0;
    std::chrono::steady_clock::time_point runStartTime_{};
};

} // namespace OptimizerHelpers
