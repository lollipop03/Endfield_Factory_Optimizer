/**
 * @file WasmBindings.cpp
 * @brief Emscripten embind bridge exposing GameData and OptimizerSession to TypeScript/JS.
 *
 * Designed for minimal serialization overhead during active optimization:
 * - Full snapshots (`getStateJson`) include ports and optional A* routes for idle/edit states.
 * - Live frames (`getLiveFrameJson`) emit compact pose tuples `[id, x, y, rotation]` plus stats
 *   so browser visualization does not impede SA computation.
 */

#include "core/GameData.h"
#include "core/BlueprintParser.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/StateHelpers.h"

#include <emscripten/bind.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>
#include <vector>

using json = nlohmann::json;
using namespace OptimizerHelpers;

namespace {

json portToJson(const Port& p) {
    return json{
        {"x", p.x},
        {"y", p.y},
        {"dx", p.dx},
        {"dy", p.dy},
        {"kind", transportKindToString(p.kind)}
    };
}

json portsToJson(const std::vector<Port>& ports) {
    json arr = json::array();
    for (const auto& p : ports) {
        arr.push_back(portToJson(p));
    }
    return arr;
}

json netsToJson(const std::vector<LogicNet>& nets) {
    json netsJson = json::array();
    for (const auto& net : nets) {
        netsJson.push_back({
            {"srcId", net.srcId},
            {"dstId", net.dstId},
            {"itemId", net.itemId},
            {"srcPortIdx", net.srcPortIdx},
            {"dstPortIdx", net.dstPortIdx},
            {"transport", transportKindToString(net.transport)}
        });
    }
    return netsJson;
}

json routedNetsToJson(const std::vector<RoutedNet>& routes) {
    json routedJson = json::array();
    for (const auto& r : routes) {
        json pathArr = json::array();
        for (const auto& pt : r.path) {
            pathArr.push_back({pt.x, pt.y});
        }
        routedJson.push_back({
            {"netIdx", r.netIdx},
            {"success", r.success},
            {"length", r.length},
            {"bends", r.bends},
            {"intersections", r.intersections},
            {"srcPortIdx", r.srcPortIdx},
            {"dstPortIdx", r.dstPortIdx},
            {"transport", transportKindToString(r.transport)},
            {"path", std::move(pathArr)}
        });
    }
    return routedJson;
}

json statsToJson(const CompactorSA::StatsSnapshot& snap,
                 const OptimizerSession& session,
                 const std::vector<FacilityNode>& nodesForBreakdown,
                 const std::vector<LogicNet>& netsForBreakdown) {
    const int activeW = snap.gridW > 0 ? snap.gridW : session.grid.width;
    const int activeH = snap.gridH > 0 ? snap.gridH : session.grid.height;
    const int regionPenalty = OptimizerGeometry::calcRegionFacilityPenalty(nodesForBreakdown, &session.ioLineConfig);
    const int busPenalty = OptimizerGeometry::calcWolongBusPenalty(nodesForBreakdown, &session.ioLineConfig);
    const int waterPenalty = OptimizerGeometry::calcWaterEntryPenalty(nodesForBreakdown, activeW, activeH, &session.ioLineConfig);
    const int conduitPenalty = OptimizerGeometry::calcConduitPenalty(nodesForBreakdown, &netsForBreakdown, &session.ioLineConfig);
    return json{
        {"temperature", snap.temperature},
        {"iteration", session.sa.iterationCount.load()},
        {"energy", snap.energy},
        {"bestEnergy", snap.hasBest ? json(snap.bestEnergy) : json(nullptr)},
        {"hasBest", snap.hasBest},
        {"hasBestValid", snap.hasBestValid},
        {"bestValidGridW", snap.bestValidGridW},
        {"bestValidGridH", snap.bestValidGridH},
        {"gridW", activeW},
        {"gridH", activeH},
        {"isValid", snap.isValid},
        {"wireLen", snap.wireLen},
        {"overlap", snap.overlap},
        {"oob", snap.oob},
        {"unrouted", snap.unrouted},
        {"bends", snap.bends},
        {"powerPenalty", snap.powerPenalty},
        {"ioLinePenalty", snap.ioLinePenalty},
        {"regionPenalty", regionPenalty},
        {"busPenalty", busPenalty},
        {"waterPenalty", waterPenalty},
        {"conduitPenalty", conduitPenalty},
        {"region", regionModeToString(session.ioLineConfig.region)},
        {"isSingleThreadRunning", session.isSingleThreadRunning()},
        {"isParallelRunning", session.isParallelRunning()},
        {"isOptimizing", session.isOptimizing()},
        {"canUndo", !session.sa.snapshotState.empty()},
        {"supportsParallel", OptimizerSession::supportsParallel()},
        {"phase", session.phase},
        {"progressPercent", session.progressPercent()}
    };
}

class WasmOptimizer {
public:
    WasmOptimizer() {
        // Ensure GameData singleton is initialized from embedded /data/*.json.
        GameData::instance();
        session_.initEmpty(Defaults::GRID_WIDTH, Defaults::GRID_HEIGHT);
        saConfig_ = session_.sa.config;
    }

    std::string getCatalogJson() const {
        const auto& gd = GameData::instance();
        json facilities = json::array();
        for (const auto& ft : gd.getFacilityTypes()) {
            facilities.push_back({
                {"id", ft.id},
                {"displayName", ft.displayName},
                {"powerConsumption", ft.powerConsumption},
                {"powerSupplyReach", ft.powerSupplyReach},
                {"tier", ft.tier},
                {"gridW", ft.gridW},
                {"gridH", ft.gridH},
                {"wolongOnly", ft.wolongOnly},
                {"inputPorts", portsToJson(ft.inputPorts)},
                {"outputPorts", portsToJson(ft.outputPorts)},
                {"conveyorInputPorts", portsToJson(ft.conveyorInputPorts)},
                {"conveyorOutputPorts", portsToJson(ft.conveyorOutputPorts)},
                {"waterPipeInputPorts", portsToJson(ft.waterPipeInputPorts)},
                {"waterPipeOutputPorts", portsToJson(ft.waterPipeOutputPorts)}
            });
        }

        json locales = json::object();
        for (const auto& [lang, table] : gd.getLocales()) {
            locales[lang] = {
                {"facilities", table.facilities},
                {"items", table.items}
            };
        }

        json out = {
            {"facilities", std::move(facilities)},
            {"locales", std::move(locales)},
            {"constants", {
                {"pylonId", PYLON_ID},
                {"xiranitePylonId", XIRANITE_PYLON_ID},
                {"pylonRange", PYLON_RANGE},
                {"logBridgeId", LOG_BRIDGE_ID},
                {"logConvergerId", LOG_CONVERGER_ID},
                {"logSplitterId", LOG_SPLITTER_ID},
                {"logConditionerId", LOG_CONDITIONER_ID},
                {"logPipeBridgeId", LOG_PIPE_BRIDGE_ID},
                {"logPipeConvergerId", LOG_PIPE_CONVERGER_ID},
                {"logPipeSplitterId", LOG_PIPE_SPLITTER_ID},
                {"logPipeConditionerId", LOG_PIPE_CONDITIONER_ID},
                {"loaderId", LOADER_ID},
                {"unloaderId", UNLOADER_ID},
                {"depotBusPortId", DEPOT_BUS_PORT_ID},
                {"depotBusSectionId", DEPOT_BUS_SECTION_ID},
                {"pump1Id", PUMP_1_ID},
                {"pump2Id", PUMP_2_ID},
                {"gasPump1Id", GAS_PUMP_1_ID},
                {"pipeLoader1Id", PIPE_LOADER_1_ID},
                {"pipeLoader2Id", PIPE_LOADER_2_ID},
                {"pipeUnloader1Id", PIPE_UNLOADER_1_ID},
                {"pipeUnloader2Id", PIPE_UNLOADER_2_ID},
                {"udPipeMaxDistance", UDPIPE_MAX_DISTANCE}
            }},
            {"defaults", {
                {"gridWidth", Defaults::GRID_WIDTH},
                {"gridHeight", Defaults::GRID_HEIGHT},
                {"guiMinGridSize", Defaults::GUI_MIN_GRID_SIZE},
                {"guiMaxGridSize", Defaults::GUI_MAX_GRID_SIZE},
                {"initialTemp", Defaults::INITIAL_TEMP},
                {"minInitialTemp", Defaults::MIN_INITIAL_TEMP},
                {"maxInitialTemp", Defaults::GUI_MAX_INITIAL_TEMP},
                {"coolingRate", Defaults::COOLING_RATE},
                {"minCoolingRate", Defaults::MIN_COOLING_RATE},
                {"maxCoolingRate", Defaults::MAX_COOLING_RATE},
                {"stepsPerFrame", Defaults::STEPS_PER_FRAME},
                {"minStepsPerFrame", Defaults::MIN_STEPS_PER_FRAME},
                {"maxStepsPerFrame", Defaults::MAX_STEPS_PER_FRAME},
                {"defaultThreads", Defaults::DEFAULT_GUI_THREADS},
                {"minThreads", Defaults::MIN_GUI_THREADS},
                {"maxThreads", Defaults::MAX_GUI_THREADS},
                {"autoShrink", Defaults::AUTO_SHRINK},
                {"enableLP", Defaults::ENABLE_LP},
                {"enableDynamicPorts", Defaults::ENABLE_DYNAMIC_PORTS},
                {"autoManagePylons", Defaults::AUTO_MANAGE_PYLONS},
                {"minIOLength", Defaults::MIN_IO_LENGTH},
                {"maxIOLength", Defaults::MAX_IO_LENGTH}
            }},
            {"counts", {
                {"facilities", gd.getFacilityTypes().size()},
                {"items", gd.getItems().size()},
                {"recipes", gd.getRecipes().size()}
            }},
            {"supportsParallel", OptimizerSession::supportsParallel()}
        };
        return out.dump();
    }

    std::string getStateJson(bool includeRouting) {
        if (!session_.isOptimizing() && session_.routingDirty) {
            session_.updateRoutes();
            session_.commitRoutedPorts();
        }

        json nodesJson = json::array();
        for (const auto& n : session_.nodes) {
            nodesJson.push_back({
                {"id", n.id},
                {"typeId", n.typeId},
                {"baseW", n.baseW},
                {"baseH", n.baseH},
                {"x", n.x},
                {"y", n.y},
                {"rotation", n.rotation},
                {"recipeId", n.recipeId},
                {"pinned", n.pinned}
            });
        }

        json netsJson = netsToJson(session_.nets);

        json routedJson = includeRouting ? routedNetsToJson(session_.routedNets) : json::array();

        const auto snap = session_.sa.getStatsSnapshot();
        const auto diag = OptimizerGeometry::analyzeLayoutDiagnostics(
            session_.nodes, session_.grid.width, session_.grid.height, &session_.ioLineConfig, &session_.nets);
        json paretoJson = json::array();
        for (const auto& p : session_.sa.getParetoFrontier()) {
            paretoJson.push_back({
                {"gridW", p.gridW},
                {"gridH", p.gridH},
                {"area", p.area},
                {"routedLength", p.routedLength},
                {"bends", p.bends},
                {"energy", p.energy}
            });
        }
        json out = {
            {"grid", {{"width", session_.grid.width}, {"height", session_.grid.height}}},
            {"ioLines", {
                {"enabled", session_.ioLineConfig.enabled},
                {"region", regionModeToString(session_.ioLineConfig.region)},
                {"lengths", session_.ioLineConfig.lengths},
                {"waterSides", session_.ioLineConfig.waterSides},
                {"maxBusPorts", session_.ioLineConfig.maxBusPorts},
                {"maxBusSections", session_.ioLineConfig.maxBusSections}
            }},
            {"nodes", std::move(nodesJson)},
            {"nets", std::move(netsJson)},
            {"routedNets", std::move(routedJson)},
            {"options", {
                {"initialTemp", saConfig_.initialTemp},
                {"coolingRate", saConfig_.coolingRate},
                {"autoShrink", session_.autoShrink},
                {"enableLP", session_.enableLP},
                {"enableDynamicPorts", saConfig_.enableDynamicPorts},
                {"autoManagePylons", session_.autoManagePylons},
                {"maxIterations", session_.maxIterations},
                {"seed", session_.randomSeed},
                {"budgetMs", session_.budgetMs}
            }},
            {"stats", statsToJson(snap, session_, session_.nodes, session_.nets)},
            {"diagnostics", {
                {"overlappingNodeIds", diag.overlappingNodeIds},
                {"oobNodeIds", diag.oobNodeIds},
                {"unpoweredNodeIds", diag.unpoweredNodeIds},
                {"illegalRegionNodeIds", diag.illegalRegionNodeIds},
                {"invalidValleyIONodeIds", diag.invalidValleyIONodeIds},
                {"activeBusNodeIds", diag.activeBusNodeIds},
                {"invalidBusNodeIds", diag.invalidBusNodeIds},
                {"invalidWaterNodeIds", diag.invalidWaterNodeIds},
                {"invalidConduitNetIndices", diag.invalidConduitNetIndices}
            }},
            {"paretoFrontier", std::move(paretoJson)}
        };
        return out.dump();
    }

    /**
     * @brief Live-frame snapshot for active SA animation including current nets and routed/failed paths.
     */
    std::string getLiveFrameJson() {
        session_.sa.getLatestState(liveNodesBuf_, liveRoutesBuf_, &liveNetsBuf_);
        const auto snap = session_.sa.getStatsSnapshot();
        const int activeW = snap.gridW > 0 ? snap.gridW : session_.grid.width;
        const int activeH = snap.gridH > 0 ? snap.gridH : session_.grid.height;

        json poses = json::array();
        for (const auto& n : liveNodesBuf_) {
            poses.push_back({n.id, n.x, n.y, n.rotation});
        }

        json out = {
            {"grid", {{"width", activeW}, {"height", activeH}}},
            {"poses", std::move(poses)},
            {"nets", netsToJson(liveNetsBuf_)},
            {"routedNets", routedNetsToJson(liveRoutesBuf_)},
            {"stats", statsToJson(snap, session_, liveNodesBuf_, liveNetsBuf_)}
        };
        return out.dump();
    }

    void initEmpty(int width, int height) {
        session_.initEmpty(width, height);
        session_.sa.config = saConfig_;
        session_.sa.temperature = saConfig_.initialTemp;
    }

    bool loadLayoutJson(const std::string& jsonText) {
        const bool ok = session_.loadLayoutFromJson(jsonText);
        if (ok) {
            saConfig_.enableDynamicPorts = session_.sa.config.enableDynamicPorts;
        }
        return ok;
    }

    std::string exportLayoutJson() {
        if (session_.isOptimizing()) {
            return "";
        }
        std::string out;
        if (!session_.saveLayoutToJson(out, 2)) {
            return "";
        }
        return out;
    }

    int addFacility(const std::string& typeId, int gx, int gy) {
        return session_.addFacility(typeId, gx, gy);
    }

    bool moveFacility(int nodeId, int gx, int gy) {
        return session_.moveFacility(nodeId, gx, gy);
    }

    bool rotateFacility(int nodeId) {
        return session_.rotateFacility(nodeId);
    }

    bool setFacilityPinned(int nodeId, bool pinned) {
        return session_.setFacilityPinned(nodeId, pinned);
    }

    bool removeFacility(int nodeId) {
        return session_.removeFacility(nodeId);
    }

    bool addConnection(int srcNodeId, int srcPortIdx, int dstNodeId, int dstPortIdx) {
        return session_.addConnection(srcNodeId, srcPortIdx, dstNodeId, dstPortIdx);
    }

    bool removeConnectionsOnPort(int nodeId, int portIdx, bool isOutput) {
        return session_.removeConnectionsOnPort(nodeId, portIdx, isOutput);
    }

    bool addConduitLink(int inletNodeId, int outletNodeId) {
        return session_.addConduitLink(inletNodeId, outletNodeId);
    }

    bool removeConduitLinksForNode(int nodeId) {
        return session_.removeConduitLinksForNode(nodeId);
    }

    void setGridDimensions(int width, int height, bool reheatIfRunning) {
        session_.setGridDimensions(width, height, reheatIfRunning);
    }

    void setIOLineConfig(int northLen, int westLen) {
        session_.setIOLineConfig(northLen, westLen);
    }

    void setRegionMode(const std::string& modeStr) {
        session_.setRegionMode(regionModeFromString(modeStr));
    }

    bool setWolongConfigJson(const std::string& jsonText) {
        try {
            const json j = json::parse(jsonText);
            std::array<bool, 4> sides = session_.ioLineConfig.waterSides;
            if (j.contains("waterSides") && j["waterSides"].is_array() && j["waterSides"].size() == 4) {
                for (size_t i = 0; i < 4; ++i) {
                    sides[i] = j["waterSides"][i].get<bool>();
                }
            }
            const int maxPorts = j.contains("maxBusPorts")
                ? j["maxBusPorts"].get<int>()
                : session_.ioLineConfig.maxBusPorts;
            const int maxSections = j.contains("maxBusSections")
                ? j["maxBusSections"].get<int>()
                : session_.ioLineConfig.maxBusSections;
            session_.setWolongConfig(sides, maxPorts, maxSections);
            return true;
        } catch (...) {
            return false;
        }
    }

    bool setOptionsJson(const std::string& jsonText) {
        try {
            const json j = json::parse(jsonText);
            if (j.contains("initialTemp")) {
                saConfig_.initialTemp = std::clamp(
                    j["initialTemp"].get<float>(),
                    Defaults::MIN_INITIAL_TEMP,
                    Defaults::MAX_INITIAL_TEMP);
            }
            if (j.contains("coolingRate")) {
                saConfig_.coolingRate = std::clamp(
                    j["coolingRate"].get<float>(),
                    Defaults::MIN_COOLING_RATE,
                    Defaults::MAX_COOLING_RATE);
            }
            if (j.contains("enableDynamicPorts")) {
                saConfig_.enableDynamicPorts = j["enableDynamicPorts"].get<bool>();
                if (!session_.isOptimizing()) {
                    session_.sa.config.enableDynamicPorts = saConfig_.enableDynamicPorts;
                }
            }
            if (j.contains("autoShrink")) {
                session_.autoShrink = j["autoShrink"].get<bool>();
            }
            if (j.contains("enableLP")) {
                session_.enableLP = j["enableLP"].get<bool>();
            }
            if (j.contains("autoManagePylons")) {
                session_.autoManagePylons = j["autoManagePylons"].get<bool>();
            }
            if (j.contains("maxIterations")) {
                const int maxIter = j["maxIterations"].get<int>();
                session_.maxIterations = (maxIter <= 0)
                    ? Defaults::DEFAULT_ITERATIONS
                    : std::clamp(maxIter, Defaults::MIN_EXPLICIT_ITERATIONS, Defaults::MAX_EXPLICIT_ITERATIONS);
            }
            if (j.contains("seed")) {
                const int seed = j["seed"].get<int>();
                session_.randomSeed = (seed < 0) ? -1 : seed;
            }
            if (j.contains("budgetMs")) {
                session_.budgetMs = std::max(0, j["budgetMs"].get<int>());
            }
            return true;
        } catch (...) {
            return false;
        }
    }

    void startSingleThread() {
        session_.setGridDimensions(session_.grid.width, session_.grid.height, /*reheatIfRunning=*/false);
        session_.startSingleThread(saConfig_);
    }

    void startParallel(int threads, int maxIter) {
        const int clampedThreads = std::clamp(threads, Defaults::MIN_GUI_THREADS, Defaults::MAX_GUI_THREADS);
        session_.setGridDimensions(session_.grid.width, session_.grid.height, /*reheatIfRunning=*/false);
        session_.startParallel(saConfig_, clampedThreads, maxIter);
    }

    /**
     * @brief Advances active SA by batchSteps without forcing display copies when syncDisplayState=false.
     */
    std::string stepOptimization(int batchSteps, bool syncDisplayState) {
        const bool shrunk = session_.stepOptimization(batchSteps, syncDisplayState);
        FinishSummary summary;
        const bool finished = session_.pollOptimizationFinished(&summary);

        json out = {
            {"shrunk", shrunk},
            {"finished", finished},
            {"isOptimizing", session_.isOptimizing()},
            {"iteration", session_.sa.iterationCount.load()},
            {"gridW", session_.grid.width},
            {"gridH", session_.grid.height}
        };
        if (finished) {
            out["summary"] = {
                {"appliedBestValid", summary.appliedBestValid},
                {"lpApplied", summary.lpApplied},
                {"lpReverted", summary.lpReverted},
                {"lpSkippedInvalid", summary.lpSkippedInvalid},
                {"lpAreaSaved", summary.lpAreaSaved},
                {"lpLinesFolded", summary.lpLinesFolded},
                {"pylonsAdded", summary.pylonsAdded},
                {"pylonsRemoved", summary.pylonsRemoved}
            };
        }
        return out.dump();
    }

    void stopOptimization() {
        session_.stopOptimization();
    }

    bool applyBestValid() {
        return session_.applyBestValid();
    }

    void reset() {
        session_.reset();
    }

    void undo() {
        session_.undo();
    }

private:
    OptimizerSession session_;
    CompactorSA::SAConfig saConfig_;
    std::vector<FacilityNode> liveNodesBuf_;
    std::vector<LogicNet> liveNetsBuf_;
    std::vector<RoutedNet> liveRoutesBuf_;
};

} // namespace

EMSCRIPTEN_BINDINGS(endfield_wasm) {
    emscripten::class_<WasmOptimizer>("WasmOptimizer")
        .constructor<>()
        .function("getCatalogJson", &WasmOptimizer::getCatalogJson)
        .function("getStateJson", &WasmOptimizer::getStateJson)
        .function("getLiveFrameJson", &WasmOptimizer::getLiveFrameJson)
        .function("initEmpty", &WasmOptimizer::initEmpty)
        .function("loadLayoutJson", &WasmOptimizer::loadLayoutJson)
        .function("exportLayoutJson", &WasmOptimizer::exportLayoutJson)
        .function("addFacility", &WasmOptimizer::addFacility)
        .function("moveFacility", &WasmOptimizer::moveFacility)
        .function("rotateFacility", &WasmOptimizer::rotateFacility)
        .function("setFacilityPinned", &WasmOptimizer::setFacilityPinned)
        .function("removeFacility", &WasmOptimizer::removeFacility)
        .function("addConnection", &WasmOptimizer::addConnection)
        .function("removeConnectionsOnPort", &WasmOptimizer::removeConnectionsOnPort)
        .function("addConduitLink", &WasmOptimizer::addConduitLink)
        .function("removeConduitLinksForNode", &WasmOptimizer::removeConduitLinksForNode)
        .function("setGridDimensions", &WasmOptimizer::setGridDimensions)
        .function("setIOLineConfig", &WasmOptimizer::setIOLineConfig)
        .function("setRegionMode", &WasmOptimizer::setRegionMode)
        .function("setWolongConfigJson", &WasmOptimizer::setWolongConfigJson)
        .function("setOptionsJson", &WasmOptimizer::setOptionsJson)
        .function("startSingleThread", &WasmOptimizer::startSingleThread)
        .function("startParallel", &WasmOptimizer::startParallel)
        .function("stepOptimization", &WasmOptimizer::stepOptimization)
        .function("stopOptimization", &WasmOptimizer::stopOptimization)
        .function("applyBestValid", &WasmOptimizer::applyBestValid)
        .function("reset", &WasmOptimizer::reset)
        .function("undo", &WasmOptimizer::undo);
}
