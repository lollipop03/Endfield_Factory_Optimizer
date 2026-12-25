/**
 * @file CompactorLPTests.cpp
 * @brief Deterministic unit tests for constraint-aware CompactorLP (Final & FastInProgress modes).
 */

#include "core/BlueprintParser.h"
#include "core/FacilityNode.h"
#include "core/GameData.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include "optimizer/CompactorLP.h"
#include "optimizer/CompactorSA.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/PylonManager.h"
#include "optimizer/Router.h"
#include "optimizer/StateHelpers.h"

#include "TestAssert.h"

#include <iostream>
#include <string>
#include <vector>

namespace {

using OptimizerGeometry::calcIOLinePenalty;
using OptimizerGeometry::calcOverlapArea;
using OptimizerGeometry::calcPowerPenalty;
using OptimizerGeometry::isValidNorthValleyAttachment;
using OptimizerGeometry::isValidWestValleyAttachment;

FacilityNode makeFacilityNode(int id, const std::string& typeId, int x, int y, int rotation = 0) {
    FacilityNode n;
    n.id = id;
    n.typeId = typeId;
    n.x = x;
    n.y = y;
    n.rotation = rotation;
    if (const auto* ft = GameData::instance().getFacilityType(typeId)) {
        n.baseW = ft->gridW;
        n.baseH = ft->gridH;
    }
    return n;
}

bool areAllRoutesValid(const std::vector<RoutedNet>& routes, size_t expected) {
    if (routes.size() != expected) return false;
    for (const auto& r : routes) {
        if (!r.success) return false;
    }
    return true;
}

void verifyLayoutValid(const std::vector<FacilityNode>& nodes,
                       const std::vector<LogicNet>& nets,
                       int gridW,
                       int gridH,
                       const IOLineConfig* ioCfg,
                       bool enableDynamicPorts = true) {
    CHECK_EQ(calcOverlapArea(nodes), 0);
    for (const auto& n : nodes) {
        if (OptimizerGeometry::isExteriorWaterExtractor(n, ioCfg)) continue;
        CHECK_GE(n.x, 0);
        CHECK_GE(n.y, 0);
        CHECK_LE(n.x + n.getW(), gridW);
        CHECK_LE(n.y + n.getH(), gridH);
    }
    CHECK_EQ(calcPowerPenalty(nodes, ioCfg), 0);
    CHECK_EQ(calcIOLinePenalty(nodes, ioCfg, &nets, gridW, gridH), 0);
    auto routes = Router::routeAll(nodes, nets, gridW, gridH, 10.0f, enableDynamicPorts, nullptr);
    CHECK(areAllRoutesValid(routes, nets.size()));
    CHECK(Router::verifyRouting(nodes, nets, routes, gridW, gridH, enableDynamicPorts).valid);
}

void testBasicCompaction() {
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 2, 2, 0),
        makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 12, 9, 0),
        makeFacilityNode(2, PYLON_ID, 7, 6, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0},
    };
    auto initRoutes = Router::routeAll(nodes, nets, 20, 20, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.gridW = 20;
    opts.gridH = 20;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW * res.gridH < 20 * 20);
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, nullptr);
    std::cout << "[PASS] testBasicCompaction (" << res.gridW << "x" << res.gridH << ")\n";
}

void testWestBoundaryAndCornerPortGuard() {
    // At rot=90: Refining Unit outputs face West (dx=-1) at local x=0.
    // At rot=270: Shredding Unit inputs face West (dx=-1) at local x=0.
    // Both ports require column x=0 to stay clear for routing; x must stay >= 1.
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 3, 2, 90),
        makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 3, 9, 270),
        makeFacilityNode(2, PYLON_ID, 6, 5, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0},
    };
    auto initRoutes = Router::routeAll(nodes, nets, 16, 16, 10.0f, false, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.gridW = 16;
    opts.gridH = 16;
    opts.minGridSize = 4;
    opts.allowShrinkGrid = true;
    opts.enableDynamicPorts = false;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(nodes[0].x >= 1 && nodes[1].x >= 1);
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, nullptr, false);
    std::cout << "[PASS] testWestBoundaryAndCornerPortGuard (" << res.gridW << "x" << res.gridH << ")\n";
}

void testPylonPowerPullAlong() {
    // Three unpowered Protocol Stashes block powered Refining Unit at x >= 9.
    // Electric Pylon (2x2, reach 5 => covers x in [px-5, px+7)) starts at x=3,
    // barely reaching x=9. Naive compaction would pull Pylon to x=0 and break power.
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_STORAGER_1", 0, 0, 0),
        makeFacilityNode(1, "ITEM_PORT_STORAGER_1", 3, 0, 0),
        makeFacilityNode(2, "ITEM_PORT_STORAGER_1", 6, 0, 0),
        makeFacilityNode(3, "ITEM_PORT_FURNANCE_1", 11, 0, 0),
        makeFacilityNode(4, PYLON_ID, 5, 4, 0),
    };
    std::vector<LogicNet> nets;

    CHECK(calcPowerPenalty(nodes) == 0);

    CompactorLP::Options opts;
    opts.gridW = 20;
    opts.gridH = 14;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(calcPowerPenalty(nodes) == 0);
    CHECK(nodes[3].x == 9);
    CHECK(nodes[4].x >= 3); // Pylon held >= 3 so 2x2 range [x-5, x+7) covers x=9
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, nullptr);
    std::cout << "[PASS] testPylonPowerPullAlong (pylon.x=" << nodes[4].x
              << ", box=" << res.gridW << "x" << res.gridH << ")\n";
}

void testValleyIOConstraints() {
    IOLineConfig io;
    io.enabled = true;
    io.lengths[IOLineConfig::DIR_N] = 20;
    io.lengths[IOLineConfig::DIR_W] = 20;

    // West Unloader at x=0 (rot=270 => port faces East dx=+1, 1x3)
    // North Loader at y=0 (rot=180 => port faces South dy=+1, 3x1)
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, UNLOADER_ID, 0, 7, 270),
        makeFacilityNode(1, "ITEM_PORT_FURNANCE_1", 6, 6, 0),
        makeFacilityNode(2, LOADER_ID, 10, 0, 180),
        makeFacilityNode(3, PYLON_ID, 10, 8, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0},
        {1, 2, "manual_link", 0, 0},
    };
    CHECK(isValidWestValleyAttachment(nodes[0], io));
    CHECK(isValidNorthValleyAttachment(nodes[2], io));
    auto initRoutes = Router::routeAll(nodes, nets, 20, 20, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.ioLineConfig = &io;
    opts.gridW = 20;
    opts.gridH = 20;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW * res.gridH < 20 * 20);
    CHECK(isValidWestValleyAttachment(nodes[0], io));
    CHECK(isValidNorthValleyAttachment(nodes[2], io));
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, &io);
    std::cout << "[PASS] testValleyIOConstraints (" << res.gridW << "x" << res.gridH << ")\n";
}

void testWolongDepotBusCoupling() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;

    // Bus Port (4x4) directly above Bus Section (4x8); Unloader (1x3, rot=270 => East output)
    // flush on right side of Bus Section, feeding Refining Unit with Pylon power.
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, DEPOT_BUS_PORT_ID, 6, 2, 0),
        makeFacilityNode(1, DEPOT_BUS_SECTION_ID, 6, 6, 0),
        makeFacilityNode(2, UNLOADER_ID, 10, 8, 270),
        makeFacilityNode(3, "ITEM_PORT_FURNANCE_1", 15, 8, 0),
        makeFacilityNode(4, PYLON_ID, 14, 4, 0),
    };
    std::vector<LogicNet> nets = {
        {2, 3, "manual_link", 0, 0},
    };

    CHECK(calcIOLinePenalty(nodes, &io, &nets, 24, 20) == 0);
    CHECK(calcPowerPenalty(nodes, &io) == 0);
    auto initRoutes = Router::routeAll(nodes, nets, 24, 20, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.ioLineConfig = &io;
    opts.gridW = 24;
    opts.gridH = 20;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW * res.gridH < 24 * 20);
    CHECK(calcIOLinePenalty(nodes, &io, &nets, res.gridW, res.gridH) == 0);
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, &io);
    std::cout << "[PASS] testWolongDepotBusCoupling (" << res.gridW << "x" << res.gridH << ")\n";
}

void testPerimeterEastBeltPreservation() {
    // Node 0 (rot=270 -> outputs on East face dx=+1) and Node 1 (rot=90 -> inputs on East face dx=+1).
    // Both sit at x=0..3, so the belt MUST use column x=3 -> gridW must stay >= 4!
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 0, 0, 270),
        makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 0, 4, 90),
        makeFacilityNode(2, PYLON_ID, 0, 8, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0},
    };

    auto initRoutes = Router::routeAll(nodes, nets, 10, 12, 10.0f, false, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.gridW = 10;
    opts.gridH = 12;
    opts.minGridSize = 3;
    opts.allowShrinkGrid = true;
    opts.enableDynamicPorts = false;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW >= 4); // Must not clip East perimeter belt at x=3
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, nullptr, false);
    std::cout << "[PASS] testPerimeterEastBeltPreservation (" << res.gridW << "x" << res.gridH << ")\n";
}

void testFastInProgressZeroMoveFastPath() {
    // Already maximally tight 5x5 valid layout -> FastInProgress must exit with 0 router calls.
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 0, 0, 0),
        makeFacilityNode(1, PYLON_ID, 3, 0, 0),
    };
    std::vector<LogicNet> nets;

    CompactorLP::Options opts;
    opts.gridW = 5;
    opts.gridH = 5;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FastInProgress;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(!res.improved);
    CHECK(res.routerCalls == 0);
    std::cout << "[PASS] testFastInProgressZeroMoveFastPath (routerCalls=0)\n";
}

void testFastInProgressCompactsSlack() {
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 4, 4, 0),
        makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 10, 4, 0),
        makeFacilityNode(2, PYLON_ID, 8, 9, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0},
    };
    auto initRoutes = Router::routeAll(nodes, nets, 16, 16, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.gridW = 16;
    opts.gridH = 16;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FastInProgress;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW * res.gridH < 16 * 16);
    CHECK(res.routerCalls <= 3);
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, nullptr);
    std::cout << "[PASS] testFastInProgressCompactsSlack (" << res.gridW << "x" << res.gridH
              << ", routerCalls=" << res.routerCalls << ")\n";
}

void testGameDataV15AndTransportPorts() {
    const auto& gd = GameData::instance();
    CHECK(gd.getFacilityTypes().size() == 50);
    CHECK(gd.getItems().size() == 210);
    CHECK(gd.getRecipes().size() == 320);

    const auto* crucible = gd.getFacilityType("ITEM_PORT_MIX_POOL_1");
    CHECK(crucible != nullptr);
    CHECK(crucible->gridW == 5 && crucible->gridH == 5);
    CHECK(crucible->conveyorInputPorts.size() == 2);
    CHECK(crucible->conveyorOutputPorts.size() == 2);
    CHECK(crucible->waterPipeInputPorts.size() == 2);
    CHECK(crucible->waterPipeOutputPorts.size() == 2);
    CHECK(crucible->inputPorts.size() == 4);
    CHECK(crucible->inputPorts[0].kind == TransportKind::Conveyor);
    CHECK(crucible->inputPorts[2].kind == TransportKind::Pipe);

    const auto* expanded = gd.getFacilityType("ITEM_PORT_MIX_POOL_2");
    CHECK(expanded != nullptr);
    CHECK(expanded->gridW == 6 && expanded->gridH == 5 && expanded->powerConsumption == 100);
    CHECK(expanded->conveyorInputPorts.size() == 4 && expanded->waterPipeInputPorts.size() == 2);

    const auto* purifier = gd.getFacilityType("ITEM_PORT_LIQUID_PURIFIER_1");
    CHECK(purifier != nullptr);
    CHECK(purifier->gridW == 5 && purifier->gridH == 5);
    CHECK(purifier->conveyorInputPorts.size() == 5 && purifier->conveyorOutputPorts.empty());
    CHECK(purifier->waterPipeInputPorts.size() == 3 && purifier->waterPipeOutputPorts.size() == 2);

    const auto* stash = gd.getFacilityType("ITEM_PORT_STORAGER_1");
    CHECK(stash != nullptr && stash->powerConsumption == 5);

    const auto* xiranitePylon = gd.getFacilityType(XIRANITE_PYLON_ID);
    CHECK(xiranitePylon != nullptr && xiranitePylon->powerSupplyReach == 5);

    const auto* pipeSplitter = gd.getFacilityType(LOG_PIPE_SPLITTER_ID);
    CHECK(pipeSplitter != nullptr && pipeSplitter->waterPipeInputPorts.size() == 1 &&
          pipeSplitter->waterPipeOutputPorts.size() == 3);

    CHECK(gd.isPipedItem("ITEM_LIQUID_WATER"));
    CHECK(gd.isPipedItem("ITEM_GAS_INERT"));
    CHECK(!gd.isPipedItem("ITEM_IRON_ORE"));
    std::cout << "[PASS] testGameDataV15AndTransportPorts\n";
}

void testTransportIsolationAndConnectionValidation() {
    OptimizerHelpers::OptimizerSession session;
    session.initEmpty(24, 20);
    const int pumpId = session.addFacility("ITEM_PORT_PUMP_1", 1, 6);
    const int furnaceId = session.addFacility("ITEM_PORT_FURNANCE_1", 9, 1);
    const int crucibleId = session.addFacility("ITEM_PORT_MIX_POOL_1", 9, 8);

    // Pipe output -> Conveyor input must be rejected
    CHECK(!session.addConnection(pumpId, 0, furnaceId, 0));
    // Conveyor output -> Pipe input must be rejected (crucible input 2 is Pipe)
    CHECK(!session.addConnection(furnaceId, 0, crucibleId, 2));

    // Compatible connections must succeed and tag the right TransportKind
    CHECK(session.addConnection(pumpId, 0, crucibleId, 2));
    CHECK(session.addConnection(furnaceId, 0, crucibleId, 0));
    CHECK(session.nets.size() == 2);
    CHECK(session.nets[0].transport == TransportKind::Pipe);
    CHECK(session.nets[1].transport == TransportKind::Conveyor);

    auto routes = Router::routeAll(session.nodes, session.nets, 24, 20, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(routes, 2));
    CHECK(routes[0].transport == TransportKind::Pipe);
    CHECK(routes[1].transport == TransportKind::Conveyor);

    // Ensure dynamic port selection respected transport kinds
    const auto crucibleIns = session.nodes[2].getWorldInputs();
    CHECK(crucibleIns[routes[0].dstPortIdx].kind == TransportKind::Pipe);
    CHECK(crucibleIns[routes[1].dstPortIdx].kind == TransportKind::Conveyor);
    std::cout << "[PASS] testTransportIsolationAndConnectionValidation\n";
}

void testPipeOverBeltDualLayerRouting() {
    // Vertical belt runs down x=6 (y=3..9); horizontal pipe runs right across y=6 (x=4..10).
    // On dual layers, the elevated pipe crosses the ground belt cleanly at (6, 6) with 0 same-layer intersections.
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_GRINDER_1", 5, 0, 0),       // belt out at (6,2) -> (6,3)
        makeFacilityNode(1, "ITEM_PORT_CMPT_MC_1", 5, 10, 0),      // belt in at (6,10) <- (6,9)
        makeFacilityNode(2, "ITEM_PORT_PUMP_1", 0, 5, 0),          // pipe out at (2,6) -> (3,6)
        makeFacilityNode(3, "ITEM_PORT_LIQUID_CLEANER_1", 10, 5, 0)// pipe in at (10,6) <- (9,6)
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 1, 1, TransportKind::Conveyor},
        {2, 3, "manual_pipe_link", 0, 0, TransportKind::Pipe},
    };

    auto routes = Router::routeAll(nodes, nets, 14, 14, 10.0f, false, nullptr);
    CHECK(areAllRoutesValid(routes, 2));
    CHECK(routes[0].transport == TransportKind::Conveyor);
    CHECK(routes[1].transport == TransportKind::Pipe);
    CHECK(routes[0].intersections == 0 && routes[1].intersections == 0);

    bool sharedCrossingCell = false;
    for (size_t i = 1; i + 1 < routes[0].path.size(); ++i) {
        for (size_t j = 1; j + 1 < routes[1].path.size(); ++j) {
            if (routes[0].path[i].x == routes[1].path[j].x &&
                routes[0].path[i].y == routes[1].path[j].y) {
                sharedCrossingCell = true;
            }
        }
    }
    CHECK(sharedCrossingCell);
    std::cout << "[PASS] testPipeOverBeltDualLayerRouting\n";
}

void testMixedBeltAndPipeLPCompaction() {
    // Fluid Pump -> Reactor Crucible -> Waste Treatment Unit (pipes) + Refining Unit -> Crucible (belt)
    // powered by Xiranite Pylon.
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, "ITEM_PORT_PUMP_1", 1, 9, 0),
        makeFacilityNode(1, "ITEM_PORT_FURNANCE_1", 9, 1, 0),
        makeFacilityNode(2, "ITEM_PORT_MIX_POOL_1", 8, 8, 0),
        makeFacilityNode(3, "ITEM_PORT_LIQUID_CLEANER_1", 18, 9, 0),
        makeFacilityNode(4, XIRANITE_PYLON_ID, 12, 5, 0),
        makeFacilityNode(5, XIRANITE_PYLON_ID, 4, 5, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 2, "ITEM_LIQUID_WATER", 0, 2, TransportKind::Pipe},
        {2, 3, "ITEM_LIQUID_SEWAGE", 2, 0, TransportKind::Pipe},
        {1, 2, "manual_link", 1, 0, TransportKind::Conveyor},
    };
    CHECK(calcPowerPenalty(nodes) == 0);
    auto initRoutes = Router::routeAll(nodes, nets, 24, 18, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.gridW = 24;
    opts.gridH = 18;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW * res.gridH < 24 * 18);
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, nullptr);
    std::cout << "[PASS] testMixedBeltAndPipeLPCompaction (" << res.gridW << "x" << res.gridH << ")\n";
}

void testWolongMultiHopBusChainAndOrientation() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;
    io.lengths[IOLineConfig::DIR_N] = 20; // Must be ignored in Wolong mode
    io.lengths[IOLineConfig::DIR_W] = 20;

    // 1. Standalone Depot Bus Port with outward Unloader is valid in Wolong mode.
    std::vector<FacilityNode> standalone = {
        makeFacilityNode(0, DEPOT_BUS_PORT_ID, 8, 6, 0),
        makeFacilityNode(1, UNLOADER_ID, 12, 6, 270), // right of Port, port facing East (+1,0)
    };
    CHECK(calcIOLinePenalty(standalone, &io, nullptr, 24, 20) == 0);

    // Inward-facing Unloader (rot=90 -> port faces West into Bus Port) must fail!
    standalone[1].rotation = 90;
    standalone[1].invalidatePortCache();
    CHECK(calcIOLinePenalty(standalone, &io, nullptr, 24, 20) > 0);

    // 2. Multi-hop chain with partial (>=1 tile) orthogonal edge touch:
    // Port (4x4 at 4,2) -> Section 1 (4x8 at 7,6; 1-tile overlap x=7) -> Section 2 (8x4 rot=90 at 11,13; 1-tile overlap y=13)
    // Unloader attached to Section 2 bottom edge (rot=0 -> port faces South dy=+1) feeding Refining Unit.
    std::vector<FacilityNode> chain = {
        makeFacilityNode(0, DEPOT_BUS_PORT_ID, 4, 2, 0),
        makeFacilityNode(1, DEPOT_BUS_SECTION_ID, 7, 6, 0),
        makeFacilityNode(2, DEPOT_BUS_SECTION_ID, 11, 13, 90),
        makeFacilityNode(3, UNLOADER_ID, 12, 17, 0),
        makeFacilityNode(4, "ITEM_PORT_FURNANCE_1", 12, 20, 0),
        makeFacilityNode(5, XIRANITE_PYLON_ID, 16, 19, 0),
    };
    std::vector<LogicNet> nets = {
        {3, 4, "manual_link", 0, 0, TransportKind::Conveyor},
    };
    CHECK(calcIOLinePenalty(chain, &io, &nets, 28, 26) == 0);
    CHECK(calcPowerPenalty(chain, &io) == 0);

    // Detached Section 2 (moved right by 1) must fail.
    chain[2].x += 1;
    CHECK(calcIOLinePenalty(chain, &io, &nets, 28, 26) > 0);
    chain[2].x -= 1;

    // Exceeding maxBusPorts=1 must fail, unlimited (0) allows 2 ports.
    auto twoPorts = chain;
    twoPorts.push_back(makeFacilityNode(6, DEPOT_BUS_PORT_ID, 0, 20, 0));
    CHECK(calcIOLinePenalty(twoPorts, &io, &nets, 28, 26) > 0);
    io.maxBusPorts = 0;
    CHECK(calcIOLinePenalty(twoPorts, &io, &nets, 28, 26) == 0);
    io.maxBusPorts = 1;

    // LP compaction must preserve multi-hop bus chain and shrink box cleanly.
    auto initRoutes = Router::routeAll(chain, nets, 28, 26, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));
    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.ioLineConfig = &io;
    opts.gridW = 28;
    opts.gridH = 26;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;
    const auto res = CompactorLP::compact(chain, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW * res.gridH < 28 * 26);
    verifyLayoutValid(chain, nets, res.gridW, res.gridH, &io);
    std::cout << "[PASS] testWolongMultiHopBusChainAndOrientation (" << res.gridW << "x" << res.gridH << ")\n";
}

void testWolongExteriorWaterDockingAndLP() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;
    io.waterSides = {false, true, false, true}; // East and West enabled

    // West pump at x=-3 (rot=0 -> East +X), East Acid Pump at x=22 (rot=180 -> West -X).
    // Pylon covers ONLY Reactor Crucible (does NOT reach exterior pumps -> tests power exemption).
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, PUMP_1_ID, -3, 6, 0),
        makeFacilityNode(1, PUMP_2_ID, 22, 6, 180),
        makeFacilityNode(2, "ITEM_PORT_MIX_POOL_1", 9, 5, 0),
        makeFacilityNode(3, XIRANITE_PYLON_ID, 11, 11, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 2, "ITEM_LIQUID_WATER", 0, 2, TransportKind::Pipe},
        {1, 2, "ITEM_LIQUID_WATER", 0, 3, TransportKind::Pipe},
    };

    FixedOutlineGrid grid(22, 16);
    CHECK(grid.calcOutOfBoundsPenalty(nodes, &io) == 0);
    CHECK(calcPowerPenalty(nodes, &io) == 0);
    CHECK(calcIOLinePenalty(nodes, &io, &nets, 22, 16) == 0);

    // Disabling water sides must trigger water entry penalty.
    IOLineConfig noWater = io;
    noWater.waterSides = {false, false, false, false};
    CHECK(OptimizerGeometry::calcWaterEntryPenalty(nodes, 22, 16, &noWater) > 0);

    auto initRoutes = Router::routeAll(nodes, nets, 22, 16, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, nets.size()));
    CHECK(Router::verifyRouting(nodes, nets, initRoutes, 22, 16, true).valid);

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.ioLineConfig = &io;
    opts.gridW = 22;
    opts.gridH = 16;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;

    const auto res = CompactorLP::compact(nodes, nets, opts);
    CHECK(res.valid);
    CHECK(res.improved);
    CHECK(res.gridW < 22 || res.gridH < 16);
    // West pump remains at x=-3 and East pump redocks flush at x=res.gridW.
    CHECK(nodes[0].x == -3);
    CHECK(nodes[1].x == res.gridW);
    CHECK(OptimizerGeometry::isValidExteriorWaterDock(nodes[0], res.gridW, res.gridH, io));
    CHECK(OptimizerGeometry::isValidExteriorWaterDock(nodes[1], res.gridW, res.gridH, io));
    verifyLayoutValid(nodes, nets, res.gridW, res.gridH, &io);
    std::cout << "[PASS] testWolongExteriorWaterDockingAndLP (" << res.gridW << "x" << res.gridH << ")\n";
}

void testWolongUndergroundConduitFreeWithConstraints() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;

    // Solid vertical wall of Refining Units across x=6..8 blocks all surface routes from left to right.
    // Two cross-tier Underground Conduit pairs (Single Inlet -> Manifold Outlet, Manifold Inlet -> Single Outlet)
    // must route freely underneath with 0 bends, 0 intersections, and 0 surface occupancy!
    std::vector<FacilityNode> nodes = {
        makeFacilityNode(0, PIPE_LOADER_1_ID, 1, 1, 0),    // 3x3 Inlet
        makeFacilityNode(1, PIPE_UNLOADER_2_ID, 12, 1, 0), // 3x5 Outlet Manifold
        makeFacilityNode(2, PIPE_LOADER_2_ID, 1, 7, 0),    // 3x5 Inlet Manifold
        makeFacilityNode(3, PIPE_UNLOADER_1_ID, 12, 8, 0), // 3x3 Outlet
        makeFacilityNode(4, "ITEM_PORT_FURNANCE_1", 6, 0, 0),
        makeFacilityNode(5, "ITEM_PORT_FURNANCE_1", 6, 3, 0),
        makeFacilityNode(6, "ITEM_PORT_FURNANCE_1", 6, 6, 0),
        makeFacilityNode(7, "ITEM_PORT_FURNANCE_1", 6, 9, 0),
        makeFacilityNode(8, "ITEM_PORT_FURNANCE_1", 6, 12, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "underground_conduit", -1, -1, TransportKind::UndergroundConduit},
        {2, 3, "underground_conduit", -1, -1, TransportKind::UndergroundConduit},
    };
    CHECK(OptimizerGeometry::calcConduitPenalty(nodes, &nets, &io) == 0);
    auto routes = Router::routeAll(nodes, nets, 18, 15, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(routes, 2));
    CHECK(routes[0].length == 2 && routes[0].bends == 0 && routes[0].intersections == 0);
    CHECK(routes[1].length == 2 && routes[1].bends == 0 && routes[1].intersections == 0);
    CHECK(Router::verifyRouting(nodes, nets, routes, 18, 15, true).valid);

    // Constraint 1: Duplicate 1-to-1 link fails both penalty & router.
    std::vector<LogicNet> dupNets = nets;
    dupNets.push_back({0, 3, "underground_conduit", -1, -1, TransportKind::UndergroundConduit});
    CHECK(OptimizerGeometry::calcConduitPenalty(nodes, &dupNets, &io) > 0);
    auto dupRoutes = Router::routeAll(nodes, dupNets, 18, 15, 10.0f, true, nullptr);
    CHECK(!dupRoutes[0].success && !dupRoutes[2].success);

    // Constraint 2: Inlet -> Inlet fails.
    std::vector<LogicNet> badTypeNets = {
        {0, 2, "underground_conduit", -1, -1, TransportKind::UndergroundConduit},
    };
    CHECK(OptimizerGeometry::calcConduitPenalty(nodes, &badTypeNets, &io) > 0);
    auto badTypeRoutes = Router::routeAll(nodes, badTypeNets, 18, 15, 10.0f, true, nullptr);
    CHECK(!badTypeRoutes[0].success);

    // Constraint 3: Distance > UDPIPE_MAX_DISTANCE (300) fails.
    std::vector<FacilityNode> farNodes = {
        makeFacilityNode(0, PIPE_LOADER_1_ID, 0, 0, 0),
        makeFacilityNode(1, PIPE_UNLOADER_1_ID, 305, 0, 0),
    };
    std::vector<LogicNet> farNets = {
        {0, 1, "underground_conduit", -1, -1, TransportKind::UndergroundConduit},
    };
    CHECK(OptimizerGeometry::calcConduitPenalty(farNodes, &farNets, &io) > 0);
    auto farRoutes = Router::routeAll(farNodes, farNets, 320, 10, 10.0f, true, nullptr);
    CHECK(!farRoutes[0].success);

    std::cout << "[PASS] testWolongUndergroundConduitFreeWithConstraints\n";
}

void testValleyIVBlocksWolongAndFluidFacilities() {
    const auto& gd = GameData::instance();
    int wolongOnlyCount = 0;
    int valleyAllowedCount = 0;
    for (const auto& ft : gd.getFacilityTypes()) {
        if (ft.wolongOnly) {
            ++wolongOnlyCount;
            CHECK(!gd.isAllowedInRegion(ft.id, RegionMode::ValleyIV));
        } else {
            ++valleyAllowedCount;
            CHECK(gd.isAllowedInRegion(ft.id, RegionMode::ValleyIV));
        }
        CHECK(gd.isAllowedInRegion(ft.id, RegionMode::Wolong));
    }
    CHECK(wolongOnlyCount == 29);
    CHECK(valleyAllowedCount == 21);

    // Fluid facilities, pipe logistics, Depot Bus, and Conduits must all be blocked in Valley IV.
    CHECK(!gd.isAllowedInRegion("ITEM_PORT_MIX_POOL_1", RegionMode::ValleyIV));
    CHECK(!gd.isAllowedInRegion(PUMP_1_ID, RegionMode::ValleyIV));
    CHECK(!gd.isAllowedInRegion(DEPOT_BUS_PORT_ID, RegionMode::ValleyIV));
    CHECK(!gd.isAllowedInRegion(PIPE_LOADER_1_ID, RegionMode::ValleyIV));
    CHECK(!gd.isAllowedInRegion(LOG_PIPE_SPLITTER_ID, RegionMode::ValleyIV));
    CHECK(gd.isAllowedInRegion("ITEM_PORT_FURNANCE_1", RegionMode::ValleyIV));
    CHECK(gd.isAllowedInRegion(PYLON_ID, RegionMode::ValleyIV));

    IOLineConfig valleyIO;
    valleyIO.region = RegionMode::ValleyIV;
    IOLineConfig wolongIO;
    wolongIO.region = RegionMode::Wolong;

    std::vector<FacilityNode> fluidNodes = {
        makeFacilityNode(0, "ITEM_PORT_MIX_POOL_1", 2, 2, 0),
        makeFacilityNode(1, "ITEM_PORT_FURNANCE_1", 10, 2, 0),
    };
    CHECK(OptimizerGeometry::calcRegionFacilityPenalty(fluidNodes, &valleyIO) > 0);
    CHECK(calcIOLinePenalty(fluidNodes, &valleyIO, nullptr, 20, 20) > 0);
    CHECK(OptimizerGeometry::calcRegionFacilityPenalty(fluidNodes, &wolongIO) == 0);
    std::cout << "[PASS] testValleyIVBlocksWolongAndFluidFacilities (29 wolongOnly, 21 valleyAllowed)\n";
}

void testGameDataLocalization() {
    const auto& gd = GameData::instance();
    const auto& locales = gd.getLocales();
    for (const char* code : {"en", "ko", "ja", "zh-Hans", "zh-Hant"}) {
        CHECK(locales.count(code) == 1);
        CHECK_EQ(locales.at(code).facilities.size(), gd.getFacilityTypes().size());
        CHECK_EQ(locales.at(code).items.size(), gd.getItems().size());
    }

    // Default FacilityType::displayName is populated from data/lang/en.json.
    const auto* refining = gd.getFacilityType("ITEM_PORT_FURNANCE_1");
    CHECK(refining != nullptr);
    CHECK_EQ(refining->displayName, std::string("Refining Unit"));

    // Explicit multi-language lookup (including case-insensitive ASCII ID normalization).
    CHECK_EQ(gd.getFacilityDisplayName("ITEM_PORT_FURNANCE_1", "en"), std::string("Refining Unit"));
    CHECK_EQ(gd.getFacilityDisplayName("ITEM_PORT_FURNANCE_1", "ko"), std::string("\xEC\xA0\x95\xEB\xA0\xA8\xEB\xA1\x9C")); // 정련로
    CHECK_EQ(gd.getFacilityDisplayName("item_port_furnance_1", "ko"), std::string("\xEC\xA0\x95\xEB\xA0\xA8\xEB\xA1\x9C"));
    CHECK_EQ(gd.getFacilityDisplayName("ITEM_PORT_FURNANCE_1", "ja"), std::string("\xE7\xB2\xBE\xE9\x8C\xAC\xE7\x82\x89")); // 精錬炉
    CHECK_EQ(gd.getFacilityDisplayName("ITEM_PORT_FURNANCE_1", "zh-Hans"), std::string("\xE7\xB2\xBE\xE7\x82\xBC\xE7\x82\x89")); // 精炼炉
    CHECK_EQ(gd.getFacilityDisplayName("ITEM_PORT_FURNANCE_1", "zh-Hant"), std::string("\xE7\xB2\xBE\xE7\x85\x89\xE7\x88\x90")); // 精煉爐
    CHECK_EQ(gd.getItemDisplayName("ITEM_ORIGINIUM_ORE", "en"), std::string("Originium Ore"));
    CHECK_EQ(gd.getItemDisplayName("item_originium_ore", "ko"),
             std::string("\xEC\x98\xA4\xEB\xA6\xAC\xEC\xA7\x80\xEB\x8A\x84 \xEA\xB4\x91\xEB\xAC\xBC")); // 오리지늄 광물

    // Unknown locale falls back to English; unknown ID falls back to raw ID.
    CHECK_EQ(gd.getFacilityDisplayName("ITEM_PORT_FURNANCE_1", "zz"), std::string("Refining Unit"));
    CHECK_EQ(gd.getFacilityDisplayName("UNKNOWN_FACILITY_ID", "ko"), std::string("UNKNOWN_FACILITY_ID"));
    CHECK_EQ(gd.getItemDisplayName("UNKNOWN_ITEM_ID", "ko"), std::string("UNKNOWN_ITEM_ID"));
    std::cout << "[PASS] testGameDataLocalization (" << locales.size() << " locales)\n";
}

void testLayoutDiagnostics() {
    // 1. Valley IV: overlap, OOB, unpowered, illegal region facility, invalid Valley IO
    IOLineConfig valley;
    valley.region = RegionMode::ValleyIV;
    valley.lengths[IOLineConfig::DIR_N] = 10;

    std::vector<FacilityNode> vNodes = {
        makeFacilityNode(1, "ITEM_PORT_FURNANCE_1", 1, 1, 0),    // overlaps node 2, unpowered
        makeFacilityNode(2, "ITEM_PORT_GRINDER_1", 2, 1, 0),     // overlaps node 1, unpowered
        makeFacilityNode(3, "ITEM_PORT_SHAPER_1", 18, 1, 0),     // OOB (18+3 > 20), unpowered
        makeFacilityNode(4, "ITEM_PORT_MIX_POOL_1", 1, 10, 0),   // wolongOnly in Valley IV, unpowered
        makeFacilityNode(5, "ITEM_PORT_UNLOADER_1", 4, 8, 0),    // detached from North IO line
    };
    const auto vDiag = OptimizerGeometry::analyzeLayoutDiagnostics(vNodes, 20, 20, &valley, nullptr);
    CHECK_EQ(vDiag.overlappingNodeIds.size(), 2u);
    CHECK_EQ(vDiag.oobNodeIds.size(), 1u);
    CHECK_EQ(vDiag.oobNodeIds[0], 3);
    CHECK_EQ(vDiag.illegalRegionNodeIds.size(), 1u);
    CHECK_EQ(vDiag.illegalRegionNodeIds[0], 4);
    CHECK_EQ(vDiag.invalidValleyIONodeIds.size(), 1u);
    CHECK_EQ(vDiag.invalidValleyIONodeIds[0], 5);
    CHECK_EQ(vDiag.unpoweredNodeIds.size(), 4u);

    // 2. Wolong: active vs disconnected bus, unattached loader, mis-docked pump, over-range conduit
    IOLineConfig wolong;
    wolong.region = RegionMode::Wolong;
    wolong.waterSides = {false, false, false, true}; // West only
    wolong.maxBusPorts = 1;
    wolong.maxBusSections = 12;

    std::vector<FacilityNode> wNodes = {
        makeFacilityNode(10, DEPOT_BUS_PORT_ID, 0, 0, 0),        // active bus port (4x4)
        makeFacilityNode(11, DEPOT_BUS_SECTION_ID, 4, 0, 90),    // connected bus section (8x4)
        makeFacilityNode(12, DEPOT_BUS_SECTION_ID, 15, 0, 90),   // disconnected bus section
        makeFacilityNode(13, UNLOADER_ID, 15, 10, 0),            // unattached loader
        makeFacilityNode(14, PUMP_1_ID, 2, 12, 0),               // interior pump (not docked outside West)
        makeFacilityNode(15, PIPE_LOADER_1_ID, 0, 14, 0),        // conduit inlet
        makeFacilityNode(16, PIPE_UNLOADER_1_ID, 350, 14, 0),    // conduit outlet (> 300m + OOB)
        makeFacilityNode(17, XIRANITE_PYLON_ID, 6, 6, 0),        // powers nearby buildings
    };
    std::vector<LogicNet> wNets = {
        LogicNet{15, 16, "", -1, -1, TransportKind::UndergroundConduit},
    };
    const auto wDiag = OptimizerGeometry::analyzeLayoutDiagnostics(wNodes, 24, 20, &wolong, &wNets);
    CHECK_EQ(wDiag.activeBusNodeIds.size(), 2u);
    CHECK_EQ(wDiag.invalidBusNodeIds.size(), 2u); // disconnected section 12 + unattached loader 13
    CHECK_EQ(wDiag.invalidWaterNodeIds.size(), 1u);
    CHECK_EQ(wDiag.invalidWaterNodeIds[0], 14);
    CHECK_EQ(wDiag.invalidConduitNetIndices.size(), 1u);
    CHECK_EQ(wDiag.invalidConduitNetIndices[0], 0);
    // Exterior pump is OOB-exempt even when mis-docked, while node 16 at x=350 is OOB.
    CHECK_EQ(wDiag.oobNodeIds.size(), 1u);
    CHECK_EQ(wDiag.oobNodeIds[0], 16);
    std::cout << "[PASS] testLayoutDiagnostics\n";
}

void testPinnedFacilityPreservation() {
    // 1. Legacy JSON without "pinned" defaults to false; explicit pinned=true round-trips.
    {
        const std::string legacyJson =
            R"({"nodes":[{"id":0,"typeId":"ITEM_PORT_FURNANCE_1","baseW":3,"baseH":3,"x":2,"y":3,"rotation":90,"recipeId":"","connectedNodeIds":[]}],"nets":[]})";
        BlueprintParser::Layout loaded;
        CHECK(BlueprintParser::deserializeLayoutFromString(loaded, legacyJson));
        CHECK_EQ(loaded.nodes.size(), 1u);
        CHECK(!loaded.nodes[0].pinned);

        loaded.nodes[0].pinned = true;
        std::string serialized;
        CHECK(BlueprintParser::serializeLayoutToString(loaded, serialized, -1));

        BlueprintParser::Layout roundTripped;
        CHECK(BlueprintParser::deserializeLayoutFromString(roundTripped, serialized));
        CHECK_EQ(roundTripped.nodes.size(), 1u);
        CHECK(roundTripped.nodes[0].pinned);
        CHECK_EQ(roundTripped.nodes[0].x, 2);
        CHECK_EQ(roundTripped.nodes[0].y, 3);
        CHECK_EQ(roundTripped.nodes[0].rotation, 90);
    }

    // 2a. CompactorLP (FullFinal + allowShrinkGrid) preserves a pinned facility away from origin
    //     (including empty columns/rows before it that empty-line folding must not collapse) while
    //     compacting unpinned facilities around it.
    {
        std::vector<FacilityNode> nodes = {
            makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 6, 5, 90),
            makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 14, 5, 0),
            makeFacilityNode(2, PYLON_ID, 10, 8, 0),
        };
        nodes[0].pinned = true;
        std::vector<LogicNet> nets = {
            {0, 1, "manual_link", 0, 0},
        };
        auto initRoutes = Router::routeAll(nodes, nets, 20, 16, 10.0f, true, nullptr);
        CHECK(areAllRoutesValid(initRoutes, nets.size()));

        CompactorLP::Options opts;
        opts.initialRoutes = &initRoutes;
        opts.gridW = 20;
        opts.gridH = 16;
        opts.minGridSize = 5;
        opts.allowShrinkGrid = true;
        opts.mode = CompactorLP::Mode::FullFinal;

        const auto res = CompactorLP::compact(nodes, nets, opts);
        CHECK(res.valid);
        CHECK(res.improved);
        CHECK(res.gridW * res.gridH < 20 * 16);
        CHECK_GE(res.gridW, 9);
        CHECK_GE(res.gridH, 8);
        CHECK(nodes[0].pinned);
        CHECK_EQ(nodes[0].x, 6);
        CHECK_EQ(nodes[0].y, 5);
        CHECK_EQ(nodes[0].rotation, 90);
        CHECK(nodes[1].x != 14 || nodes[1].y != 5);
        verifyLayoutValid(nodes, nets, res.gridW, res.gridH, nullptr);
    }

    // 2b. Pinned East exterior Wolong water pump stays locked at x == gridW while gridH shrinks.
    {
        IOLineConfig io;
        io.enabled = true;
        io.region = RegionMode::Wolong;
        io.waterSides = {false, true, false, false}; // East only

        std::vector<FacilityNode> nodes = {
            makeFacilityNode(0, PUMP_1_ID, 18, 4, 180),
            makeFacilityNode(1, "ITEM_PORT_MIX_POOL_1", 6, 4, 0),
            makeFacilityNode(2, XIRANITE_PYLON_ID, 8, 11, 0),
        };
        nodes[0].pinned = true;
        std::vector<LogicNet> nets = {
            {0, 1, "ITEM_LIQUID_WATER", 0, 2, TransportKind::Pipe},
        };
        auto initRoutes = Router::routeAll(nodes, nets, 18, 16, 10.0f, true, nullptr);
        CHECK(areAllRoutesValid(initRoutes, nets.size()));

        CompactorLP::Options opts;
        opts.initialRoutes = &initRoutes;
        opts.ioLineConfig = &io;
        opts.gridW = 18;
        opts.gridH = 16;
        opts.minGridSize = 5;
        opts.allowShrinkGrid = true;
        opts.mode = CompactorLP::Mode::FullFinal;

        const auto res = CompactorLP::compact(nodes, nets, opts);
        CHECK(res.valid);
        CHECK(res.improved);
        CHECK_EQ(res.gridW, 18);
        CHECK_LT(res.gridH, 16);
        CHECK(nodes[0].pinned);
        CHECK_EQ(nodes[0].x, 18);
        CHECK_EQ(nodes[0].y, 4);
        CHECK_EQ(nodes[0].rotation, 180);
        verifyLayoutValid(nodes, nets, res.gridW, res.gridH, &io);
    }

    // 3. CompactorSA optimization over several hundred steps never alters a pinned facility's
    //    (x, y, rotation) while moving unpinned facilities.
    {
        OptimizerHelpers::OptimizerSession session;
        session.initEmpty(20, 20);
        const int pinnedId = session.addFacility("ITEM_PORT_FURNANCE_1", 7, 6);
        const int freeId1 = session.addFacility("ITEM_PORT_GRINDER_1", 13, 12);
        const int freeId2 = session.addFacility(PYLON_ID, 10, 9);
        CHECK(session.rotateFacility(pinnedId)); // rotation = 90
        CHECK(session.addConnection(pinnedId, 0, freeId1, 0));

        CHECK(!session.setFacilityPinned(9999, true));
        CHECK(session.setFacilityPinned(pinnedId, true));
        CHECK(session.setFacilityPinned(pinnedId, true)); // idempotent no-op
        CHECK(session.nodes[0].pinned);
        CHECK(!session.nodes[1].pinned);
        CHECK(!session.nodes[2].pinned);

        CompactorSA::SAConfig cfg = session.sa.config;
        cfg.initialTemp = 50.0f;
        cfg.coolingRate = 0.999f;
        session.maxIterations = 600;
        session.autoShrink = true;
        session.enableLP = true;
        session.startSingleThread(cfg);

        bool unpinnedMoved = false;
        while (session.isSingleThreadRunning()) {
            session.stepOptimization(100, /*syncDisplayState=*/true);
            CHECK_EQ(session.nodes[0].id, pinnedId);
            CHECK_EQ(session.nodes[0].x, 7);
            CHECK_EQ(session.nodes[0].y, 6);
            CHECK_EQ(session.nodes[0].rotation, 90);
            CHECK(session.nodes[0].pinned);
            if (session.nodes[1].x != 13 || session.nodes[1].y != 12 || session.nodes[1].rotation != 0 ||
                session.nodes[2].x != 10 || session.nodes[2].y != 9 || session.nodes[2].rotation != 0) {
                unpinnedMoved = true;
            }
        }
        session.pollOptimizationFinished();

        CHECK(unpinnedMoved);
        CHECK_EQ(session.nodes[0].x, 7);
        CHECK_EQ(session.nodes[0].y, 6);
        CHECK_EQ(session.nodes[0].rotation, 90);
        CHECK(session.nodes[0].pinned);

        // Single movable node fallback (SWAP -> MOVE) and all-pinned no-op safety.
        CHECK(session.setFacilityPinned(freeId2, true));
        const int fixed2X = session.nodes[2].x;
        const int fixed2Y = session.nodes[2].y;
        const int fixed2Rot = session.nodes[2].rotation;
        session.maxIterations = 120;
        session.startSingleThread(cfg);
        while (session.isSingleThreadRunning()) {
            session.stepOptimization(60, /*syncDisplayState=*/true);
            CHECK_EQ(session.nodes[0].x, 7);
            CHECK_EQ(session.nodes[0].y, 6);
            CHECK_EQ(session.nodes[0].rotation, 90);
            CHECK_EQ(session.nodes[2].x, fixed2X);
            CHECK_EQ(session.nodes[2].y, fixed2Y);
            CHECK_EQ(session.nodes[2].rotation, fixed2Rot);
        }
        session.pollOptimizationFinished();
        CHECK_EQ(session.nodes[0].x, 7);
        CHECK_EQ(session.nodes[0].y, 6);
        CHECK_EQ(session.nodes[0].rotation, 90);
        CHECK_EQ(session.nodes[2].x, fixed2X);
        CHECK_EQ(session.nodes[2].y, fixed2Y);
        CHECK_EQ(session.nodes[2].rotation, fixed2Rot);

        CHECK(session.setFacilityPinned(freeId1, true));
        const int fixed1X = session.nodes[1].x;
        const int fixed1Y = session.nodes[1].y;
        const int fixed1Rot = session.nodes[1].rotation;
        session.maxIterations = 50;
        session.startSingleThread(cfg);
        while (session.isSingleThreadRunning()) {
            session.stepOptimization(50, /*syncDisplayState=*/true);
        }
        session.pollOptimizationFinished();
        CHECK_EQ(session.nodes[0].x, 7);
        CHECK_EQ(session.nodes[0].y, 6);
        CHECK_EQ(session.nodes[0].rotation, 90);
        CHECK_EQ(session.nodes[1].x, fixed1X);
        CHECK_EQ(session.nodes[1].y, fixed1Y);
        CHECK_EQ(session.nodes[1].rotation, fixed1Rot);
        CHECK_EQ(session.nodes[2].x, fixed2X);
        CHECK_EQ(session.nodes[2].y, fixed2Y);
        CHECK_EQ(session.nodes[2].rotation, fixed2Rot);

        CHECK(session.setFacilityPinned(pinnedId, false));
        CHECK(!session.nodes[0].pinned);
    }

    std::cout << "[PASS] testPinnedFacilityPreservation\n";
}

void testAutoPylonManagement() {
    auto countPylons = [](const std::vector<FacilityNode>& nodes) {
        int count = 0;
        for (const auto& n : nodes) {
            if (OptimizerGeometry::getNodePowerSupplyReach(n) > 0) ++count;
        }
        return count;
    };

    // 1. Default autoManagePylons=false leaves pylon count untouched (no add on starvation, no prune on excess).
    {
        OptimizerHelpers::OptimizerSession session;
        CHECK(!session.autoManagePylons);
        session.initEmpty(18, 18);
        const int a = session.addFacility("ITEM_PORT_FURNANCE_1", 2, 2);
        const int b = session.addFacility("ITEM_PORT_GRINDER_1", 8, 2);
        CHECK(session.addConnection(a, 0, b, 0));

        CompactorSA::SAConfig cfg = session.sa.config;
        cfg.initialTemp = 30.0f;
        cfg.coolingRate = 0.999f;
        session.maxIterations = 300;
        session.startSingleThread(cfg);
        while (session.isSingleThreadRunning()) {
            session.stepOptimization(150, /*syncDisplayState=*/false);
        }
        const auto summary = session.finishOptimization();
        CHECK_EQ(summary.pylonsAdded, 0);
        CHECK_EQ(summary.pylonsRemoved, 0);
        CHECK_EQ(countPylons(session.nodes), 0);
        CHECK_GT(session.sa.currentState.curPowerPenalty, 0);
    }

    // 2. Valley IV 0-pylon starvation bootstrap + ST-SA + LP + Undo/Reset fidelity.
    {
        OptimizerHelpers::OptimizerSession session;
        session.initEmpty(18, 18);
        session.autoManagePylons = true;
        session.autoShrink = true;
        session.enableLP = true;
        const int a = session.addFacility("ITEM_PORT_FURNANCE_1", 2, 2);
        const int b = session.addFacility("ITEM_PORT_GRINDER_1", 9, 2);
        CHECK(session.addConnection(a, 0, b, 0));
        CHECK_EQ(countPylons(session.nodes), 0);

        CompactorSA::SAConfig cfg = session.sa.config;
        cfg.initialTemp = 40.0f;
        cfg.coolingRate = 0.999f;
        session.maxIterations = 1200;
        session.startSingleThread(cfg);
        while (session.isSingleThreadRunning()) {
            session.stepOptimization(200, /*syncDisplayState=*/true);
        }
        const auto summary = session.finishOptimization();
        CHECK(session.sa.currentState.isValid());
        CHECK_EQ(session.sa.currentState.curPowerPenalty, 0);
        CHECK_GE(summary.pylonsAdded, 1);
        CHECK_EQ(countPylons(session.nodes), 1);
        for (const auto& n : session.nodes) {
            if (isPowerPylonType(n.typeId)) {
                CHECK(n.typeId == PYLON_ID); // Valley IV must add Electric Pylon only
            }
        }
        verifyLayoutValid(session.nodes, session.nets, session.grid.width, session.grid.height, &session.ioLineConfig);

        // Undo restores pre-optimization user nodes (0 pylons) cleanly.
        session.undo();
        CHECK_EQ(session.nodes.size(), 2u);
        CHECK_EQ(countPylons(session.nodes), 0);

        // Reset restores initial layout (0 pylons) cleanly.
        session.reset();
        CHECK_EQ(session.nodes.size(), 2u);
        CHECK_EQ(countPylons(session.nodes), 0);
    }

    // 3. Pinned starvation (2 pinned machines >16 cells apart with 1 pylon) + pinned pylon preservation.
    {
        OptimizerHelpers::OptimizerSession session;
        session.initEmpty(26, 14);
        session.autoManagePylons = true;
        session.autoShrink = false;
        session.enableLP = true;
        const int left = session.addFacility("ITEM_PORT_FURNANCE_1", 1, 4);
        const int right = session.addFacility("ITEM_PORT_GRINDER_1", 21, 4);
        const int p0 = session.addFacility(PYLON_ID, 5, 4);
        CHECK(session.setFacilityPinned(left, true));
        CHECK(session.setFacilityPinned(right, true));
        CHECK(session.setFacilityPinned(p0, true));

        CompactorSA::SAConfig cfg = session.sa.config;
        session.maxIterations = 400;
        session.startSingleThread(cfg);
        while (session.isSingleThreadRunning()) {
            session.stepOptimization(200, /*syncDisplayState=*/false);
        }
        const auto summary = session.finishOptimization();
        CHECK(session.sa.currentState.isValid());
        CHECK_EQ(session.sa.currentState.curPowerPenalty, 0);
        CHECK_GE(summary.pylonsAdded, 1);
        CHECK_GE(countPylons(session.nodes), 2);
        // Pinned pylon p0 must remain at exact original pose.
        bool foundPinnedPylon = false;
        for (const auto& n : session.nodes) {
            if (n.id == p0) {
                foundPinnedPylon = true;
                CHECK(n.pinned);
                CHECK_EQ(n.x, 5);
                CHECK_EQ(n.y, 4);
            }
        }
        CHECK(foundPinnedPylon);
    }

    // 4. Excess pylon consolidation (2 non-redundant-in-place pylons -> 1 centered pylon) + pinned pylon kept.
    {
        // Furnace A at [1..4), Furnace B at [10..13): pylon 1 at (0,1) covers only A; pylon 2 at (14,1) covers only B.
        // Neither can be deleted in-place, but 1 centered pylon covers both!
        std::vector<FacilityNode> nodes = {
            makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 1, 4, 0),
            makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 10, 4, 0),
            makeFacilityNode(2, PYLON_ID, 0, 1, 0),   // reach [-5..7): covers A only
            makeFacilityNode(3, PYLON_ID, 14, 1, 0),  // reach [9..21): covers B only
        };
        std::vector<LogicNet> nets = {LogicNet{0, 1, "manual_link", 0, 0}};
        FixedOutlineGrid grid(18, 12);
        RouterOptions rOpts;
        rOpts.enableDynamicPorts = true;
        auto routes = Router::routeAll(nodes, nets, grid.width, grid.height, rOpts);
        CHECK(routes.size() == 1 && routes[0].success);
        CHECK_EQ(calcPowerPenalty(nodes), 0);

        const int removed = PylonManager::pruneExcessPylons(nodes, nets, grid, nullptr, rOpts, &routes);
        CHECK_EQ(removed, 1);
        CHECK_EQ(countPylons(nodes), 1);
        verifyLayoutValid(nodes, nets, grid.width, grid.height, nullptr);

        // Pinned pylons must NEVER be pruned even when fully redundant.
        std::vector<FacilityNode> pinnedNodes = {
            makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 5, 5, 0),
            makeFacilityNode(1, PYLON_ID, 5, 2, 0),
            makeFacilityNode(2, PYLON_ID, 5, 9, 0),
            makeFacilityNode(3, PYLON_ID, 9, 5, 0),
        };
        pinnedNodes[1].pinned = true;
        pinnedNodes[2].pinned = true;
        std::vector<LogicNet> emptyNets;
        const int pruned = PylonManager::pruneExcessPylons(pinnedNodes, emptyNets, grid, nullptr, rOpts, nullptr);
        CHECK_EQ(pruned, 1); // Only unpinned pylon id=3 removed
        CHECK_EQ(countPylons(pinnedNodes), 2);
        CHECK(pinnedNodes[1].id == 1 && pinnedNodes[1].pinned);
        CHECK(pinnedNodes[2].id == 2 && pinnedNodes[2].pinned);
    }

    // 5. Wolong region selects Xiranite Pylon when adding from 0 pylons, preserves Electric Pylon when present.
    {
        IOLineConfig wolongIO;
        wolongIO.enabled = true;
        wolongIO.region = RegionMode::Wolong;

        std::vector<FacilityNode> wNodes = {
            makeFacilityNode(0, "ITEM_PORT_MIX_POOL_1", 4, 4, 0),
        };
        FixedOutlineGrid grid(16, 16);
        const int added = PylonManager::bootstrapForStarvation(wNodes, grid, &wolongIO);
        CHECK_EQ(added, 1);
        CHECK_EQ(wNodes.size(), 2u);
        CHECK(wNodes[1].typeId == XIRANITE_PYLON_ID);
        CHECK_EQ(calcPowerPenalty(wNodes, &wolongIO), 0);
        CHECK_EQ(OptimizerGeometry::calcRegionFacilityPenalty(wNodes, &wolongIO), 0);

        // When Electric Pylon is already in use in Wolong, preserve that choice.
        std::vector<FacilityNode> wElec = {
            makeFacilityNode(0, "ITEM_PORT_MIX_POOL_1", 0, 0, 0),
            makeFacilityNode(1, PYLON_ID, 10, 10, 0),
        };
        CHECK(PylonManager::selectPylonType(wElec, &wolongIO) == PYLON_ID);
    }

    // 6. Post-SA repairStarvation expands a completely packed grid when no free 2x2 cell exists inside bounds.
    {
        // Two 3x3 furnaces fill a 6x3 grid completely (zero free 2x2 cells).
        std::vector<FacilityNode> packed = {
            makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 0, 0, 0),
            makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 3, 0, 0),
        };
        std::vector<LogicNet> emptyNets;
        FixedOutlineGrid grid(6, 3);
        RouterOptions rOpts;
        const int repaired = PylonManager::repairStarvation(packed, emptyNets, grid, nullptr, rOpts, nullptr);
        CHECK_EQ(repaired, 1);
        CHECK_EQ(calcPowerPenalty(packed), 0);
        CHECK_EQ(OptimizerGeometry::calcOverlapArea(packed), 0);
        CHECK_EQ(grid.calcOutOfBoundsPenalty(packed), 0);
        CHECK(grid.width > 6 || grid.height > 3);

        // With allowGridExpand=false, a completely packed grid must never grow.
        std::vector<FacilityNode> packedNoExpand = {
            makeFacilityNode(0, "ITEM_PORT_FURNANCE_1", 0, 0, 0),
            makeFacilityNode(1, "ITEM_PORT_GRINDER_1", 3, 0, 0),
        };
        FixedOutlineGrid gridNoExpand(6, 3);
        const int repairedNoExpand = PylonManager::repairStarvation(
            packedNoExpand, emptyNets, gridNoExpand, nullptr, rOpts, nullptr, /*allowGridExpand=*/false);
        CHECK_EQ(repairedNoExpand, 0);
        CHECK_EQ(gridNoExpand.width, 6);
        CHECK_EQ(gridNoExpand.height, 3);
    }

    // 7. MT-SA parallel run with autoManagePylons=true and Undo.
    {
        OptimizerHelpers::OptimizerSession session;
        session.initEmpty(18, 18);
        session.autoManagePylons = true;
        session.autoShrink = true;
        session.enableLP = true;
        const int a = session.addFacility("ITEM_PORT_FURNANCE_1", 2, 2);
        const int b = session.addFacility("ITEM_PORT_GRINDER_1", 9, 2);
        CHECK(session.addConnection(a, 0, b, 0));

        CompactorSA::SAConfig cfg = session.sa.config;
        cfg.initialTemp = 30.0f;
        cfg.coolingRate = 0.999f;
        session.startParallel(cfg, 2, 1000);
        while (session.isOptimizing()) {
            session.stepOptimization(0, /*syncDisplayState=*/false);
        }
        const auto summary = session.finishOptimization();
        CHECK(session.sa.currentState.isValid());
        CHECK_EQ(session.sa.currentState.curPowerPenalty, 0);
        CHECK_GE(summary.pylonsAdded, 1);
        verifyLayoutValid(session.nodes, session.nets, session.grid.width, session.grid.height, &session.ioLineConfig);

        session.undo();
        CHECK_EQ(session.nodes.size(), 2u);
        CHECK_EQ(countPylons(session.nodes), 0);
    }

    std::cout << "[PASS] testAutoPylonManagement\n";
}

void testWolongLoaderSpanningMultipleBusNodes() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;
    io.maxBusPorts = 1;
    io.maxBusSections = 12;

    // Case A: Horizontal Unloader (3x1, rot=0 -> dy=+1) at (4,6) and Loader (3x1, rot=0 -> dy=-1) at (5,1)
    // each spanning across Bus Port (4x4 at 2,2) and Bus Section (8x4 rot=90 at 6,2).
    std::vector<FacilityNode> horizSpan = {
        makeFacilityNode(0, DEPOT_BUS_PORT_ID, 2, 2, 0),
        makeFacilityNode(1, DEPOT_BUS_SECTION_ID, 6, 2, 90),
        makeFacilityNode(2, UNLOADER_ID, 4, 6, 0),
        makeFacilityNode(3, LOADER_ID, 5, 1, 0),
    };
    CHECK_EQ(calcIOLinePenalty(horizSpan, &io, nullptr, 20, 12), 0);
    {
        const auto diag = OptimizerGeometry::analyzeLayoutDiagnostics(horizSpan, 20, 12, &io);
        CHECK(diag.invalidBusNodeIds.empty());
        CHECK_EQ(diag.activeBusNodeIds.size(), 2u);
    }

    // Case B: Vertical Unloader (1x3, rot=270 -> dx=+1) at (6,12) spanning two vertical Bus Sections.
    std::vector<FacilityNode> vertSpan = {
        makeFacilityNode(0, DEPOT_BUS_PORT_ID, 2, 2, 0),
        makeFacilityNode(1, DEPOT_BUS_SECTION_ID, 2, 6, 0),
        makeFacilityNode(2, DEPOT_BUS_SECTION_ID, 2, 14, 0),
        makeFacilityNode(3, UNLOADER_ID, 6, 12, 270),
    };
    CHECK_EQ(calcIOLinePenalty(vertSpan, &io, nullptr, 16, 24), 0);
    {
        const auto diag = OptimizerGeometry::analyzeLayoutDiagnostics(vertSpan, 16, 24, &io);
        CHECK(diag.invalidBusNodeIds.empty());
        CHECK_EQ(diag.activeBusNodeIds.size(), 3u);
    }

    // Case C: Negative checks
    // 1) Hanging 1 cell off into empty space must fail.
    {
        auto hanging = horizSpan;
        hanging[2].x = 12; // occupies [12,15) while section ends at 14 -> (14,5) uncovered
        CHECK(calcIOLinePenalty(hanging, &io, nullptr, 20, 12) > 0);
        const auto diag = OptimizerGeometry::analyzeLayoutDiagnostics(hanging, 20, 12, &io);
        CHECK_EQ(diag.invalidBusNodeIds.size(), 1u);
        CHECK_EQ(diag.invalidBusNodeIds[0], 2);
    }
    // 2) Spanning onto an inactive/disconnected Bus Section (1-cell gap) must fail.
    {
        auto disconnected = horizSpan;
        disconnected[1].x = 7; // gap at x=6 between Port [2,6) and Section [7,15)
        disconnected[2].x = 5; // touches Port at x=5 and disconnected Section at x=7, gap at x=6
        CHECK(calcIOLinePenalty(disconnected, &io, nullptr, 20, 12) > 0);
        const auto diag = OptimizerGeometry::analyzeLayoutDiagnostics(disconnected, 20, 12, &io);
        CHECK(diag.invalidBusNodeIds.size() >= 2u);
    }
    // 3) Inward-facing port orientation while spanning must fail.
    {
        auto wrongDir = horizSpan;
        wrongDir[2].rotation = 180; // faces North into the bus instead of South
        wrongDir[2].invalidatePortCache();
        CHECK(calcIOLinePenalty(wrongDir, &io, nullptr, 20, 12) > 0);
        const auto diag = OptimizerGeometry::analyzeLayoutDiagnostics(wrongDir, 20, 12, &io);
        CHECK_EQ(diag.invalidBusNodeIds.size(), 1u);
        CHECK_EQ(diag.invalidBusNodeIds[0], 2);
    }

    // Case D: collectWolongLoaderMoveCandidates includes spanning pose (4, 6, rot=0)
    {
        const auto candidates = OptimizerGeometry::collectWolongLoaderMoveCandidates(horizSpan[2], horizSpan);
        bool foundSpan = false;
        for (const auto& cand : candidates) {
            if (cand.x == 4 && cand.y == 6 && cand.rotation == 0) {
                foundSpan = true;
                break;
            }
        }
        CHECK(foundSpan);
    }

    // Case E: LP compaction preserves spanning attachment across Bus Port + Bus Section and shrinks grid cleanly.
    std::vector<FacilityNode> compactNodes = {
        makeFacilityNode(0, DEPOT_BUS_PORT_ID, 2, 2, 0),
        makeFacilityNode(1, DEPOT_BUS_SECTION_ID, 6, 2, 90),
        makeFacilityNode(2, UNLOADER_ID, 4, 6, 0),
        makeFacilityNode(3, "ITEM_PORT_FURNANCE_1", 4, 12, 0),
        makeFacilityNode(4, XIRANITE_PYLON_ID, 8, 12, 0),
    };
    std::vector<LogicNet> compactNets = {
        {2, 3, "manual_link", 0, 0, TransportKind::Conveyor},
    };
    auto initRoutes = Router::routeAll(compactNodes, compactNets, 24, 20, 10.0f, true, nullptr);
    CHECK(areAllRoutesValid(initRoutes, compactNets.size()));

    CompactorLP::Options opts;
    opts.initialRoutes = &initRoutes;
    opts.ioLineConfig = &io;
    opts.gridW = 24;
    opts.gridH = 20;
    opts.minGridSize = 5;
    opts.allowShrinkGrid = true;
    opts.mode = CompactorLP::Mode::FullFinal;
    const auto res = CompactorLP::compact(compactNodes, compactNets, opts);
    CHECK(res.valid);
    CHECK_EQ(calcIOLinePenalty(compactNodes, &io, &compactNets, res.gridW, res.gridH), 0);
    verifyLayoutValid(compactNodes, compactNets, res.gridW, res.gridH, &io);
    std::cout << "[PASS] testWolongLoaderSpanningMultipleBusNodes (" << res.gridW << "x" << res.gridH << ")\n";
}

void testWolongDepotBusPortMobilityAndClusterTranslation() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;
    io.maxBusPorts = 1;
    io.maxBusSections = 12;

    // 1. collectWolongBusPortMoveCandidates & collectWolongBusCluster geometry checks.
    {
        std::vector<FacilityNode> nodes = {
            makeFacilityNode(0, DEPOT_BUS_PORT_ID, 20, 4, 0),
            makeFacilityNode(1, DEPOT_BUS_SECTION_ID, 20, 8, 0),
            makeFacilityNode(2, UNLOADER_ID, 19, 9, 90),     // left of Bus Section, port facing West
            makeFacilityNode(3, LOADER_ID, 24, 9, 90),       // right of Bus Section, port facing East
            makeFacilityNode(4, "ITEM_PORT_FURNANCE_1", 2, 8, 0),
            makeFacilityNode(5, DEPOT_BUS_SECTION_ID, 2, 16, 90), // disconnected bus section
        };
        const auto cluster = OptimizerGeometry::collectWolongBusCluster(0, nodes);
        CHECK_EQ(cluster.size(), 4u);
        CHECK(cluster[0] == 0 && cluster[1] == 1 && cluster[2] == 2 && cluster[3] == 3);

        const auto portCands = OptimizerGeometry::collectWolongBusPortMoveCandidates(nodes[0], nodes, 30, 22);
        CHECK(!portCands.empty());
        for (const auto& c : portCands) {
            CHECK(c.x >= 0 && c.x + 4 <= 30 && c.y >= 0 && c.y + 4 <= 22);
        }

        // Standalone Bus Port + Unloader (no Bus Sections): candidates should include back-of-unloader poses.
        std::vector<FacilityNode> noSecNodes = {
            makeFacilityNode(0, DEPOT_BUS_PORT_ID, 10, 1, 0),
            makeFacilityNode(1, UNLOADER_ID, 11, 5, 0), // port faces South -> back edge is North (y=1..4)
        };
        const auto loaderAligned = OptimizerGeometry::collectWolongBusPortMoveCandidates(noSecNodes[0], noSecNodes, 20, 16);
        bool foundBackPose = false;
        for (const auto& c : loaderAligned) {
            if (c.x == 10 && c.y == 1) {
                foundBackPose = true;
                break;
            }
        }
        CHECK(foundBackPose);
    }

    // 2. SA rigid cluster translation & individual Bus Port mobility relocate the Wolong Depot Bus assembly
    //    closer to pinned left-side production facilities while keeping busPenalty == 0 and valid routing.
    {
        OptimizerHelpers::OptimizerSession session;
        session.initEmpty(28, 18);
        session.setRegionMode(RegionMode::Wolong);
        session.autoShrink = false;
        session.enableLP = false;

        const int portId = session.addFacility(DEPOT_BUS_PORT_ID, 22, 2);
        const int secId = session.addFacility(DEPOT_BUS_SECTION_ID, 22, 6);
        const int unloaderId = session.addFacility(UNLOADER_ID, 21, 7);
        const int loaderId = session.addFacility(LOADER_ID, 21, 11);
        const int furnId = session.addFacility("ITEM_PORT_FURNANCE_1", 2, 7);
        const int pylonId = session.addFacility(XIRANITE_PYLON_ID, 6, 7);
        (void)secId;

        // Orient Unloader (port facing West: rot=90) and Loader (port facing West: rot=270) on West face of Bus Section.
        CHECK(session.rotateFacility(unloaderId)); // 90 -> port faces West (-1, 0)
        CHECK(session.rotateFacility(loaderId));   // 90
        CHECK(session.rotateFacility(loaderId));   // 180
        CHECK(session.rotateFacility(loaderId));   // 270 -> port faces West (-1, 0)

        CHECK(session.addConnection(unloaderId, 0, furnId, 0));
        CHECK(session.addConnection(furnId, 0, loaderId, 0));
        CHECK(session.setFacilityPinned(furnId, true));
        CHECK(session.setFacilityPinned(pylonId, true));

        session.updateRoutes(true);
        CHECK(session.sa.currentState.isValid());
        CHECK(session.sa.currentState.validateState(session.sa));
        const int64_t initialEnergy = session.sa.currentState.energy;

        CompactorSA::SAConfig cfg = session.sa.config;
        cfg.initialTemp = 5.0f;
        cfg.coolingRate = 0.997f;
        session.maxIterations = 1500;
        session.startSingleThread(cfg);
        while (session.isSingleThreadRunning()) {
            session.stepOptimization(150, /*syncDisplayState=*/true);
        }
        (void)session.finishOptimization();

        CHECK(session.sa.currentState.isValid());
        CHECK(session.sa.currentState.validateState(session.sa));
        CHECK(session.sa.currentState.energy < initialEnergy);
        int finalPortX = -1;
        for (const auto& nd : session.nodes) {
            if (nd.id == portId) finalPortX = nd.x;
        }
        CHECK(finalPortX >= 0 && finalPortX < 22);
        verifyLayoutValid(session.nodes, session.nets, session.grid.width, session.grid.height, &session.ioLineConfig);

        // Undo must restore both original positions and original nets cleanly.
        session.undo();
        int undoPortX = -1;
        for (const auto& nd : session.nodes) {
            if (nd.id == portId) undoPortX = nd.x;
        }
        CHECK_EQ(undoPortX, 22);
    }

    // 3. Pinned Bus Section prevents rigid cluster translation from moving the pinned node.
    {
        OptimizerHelpers::OptimizerSession session;
        session.initEmpty(26, 18);
        session.setRegionMode(RegionMode::Wolong);
        session.autoShrink = false;
        session.enableLP = false;

        session.addFacility(DEPOT_BUS_PORT_ID, 18, 2);
        const int pinnedSecId = session.addFacility(DEPOT_BUS_SECTION_ID, 18, 6);
        const int unloaderId = session.addFacility(UNLOADER_ID, 17, 7);
        const int furnId = session.addFacility("ITEM_PORT_FURNANCE_1", 2, 7);
        session.addFacility(XIRANITE_PYLON_ID, 6, 7);
        CHECK(session.rotateFacility(unloaderId)); // 90 -> West
        CHECK(session.addConnection(unloaderId, 0, furnId, 0));
        CHECK(session.setFacilityPinned(pinnedSecId, true));

        CompactorSA::SAConfig cfg = session.sa.config;
        cfg.initialTemp = 5.0f;
        cfg.coolingRate = 0.996f;
        session.startParallel(cfg, 2, 600);
        while (session.isOptimizing()) {
            session.stepOptimization(0, /*syncDisplayState=*/false);
        }
        (void)session.finishOptimization();

        bool foundPinnedSec = false;
        for (const auto& nd : session.nodes) {
            if (nd.id == pinnedSecId) {
                foundPinnedSec = true;
                CHECK(nd.pinned);
                CHECK_EQ(nd.x, 18);
                CHECK_EQ(nd.y, 6);
                CHECK_EQ(nd.rotation, 0);
            }
        }
        CHECK(foundPinnedSec);
        CHECK(session.sa.currentState.validateState(session.sa));
    }

    std::cout << "[PASS] testWolongDepotBusPortMobilityAndClusterTranslation\n";
}

} // namespace

int main() {
    // Ensure GameData loaded data/facilities.json properly.
    const auto& gd = GameData::instance();
    if (gd.getFacilityTypes().empty()) {
        std::cerr << "ERROR: GameData failed to load data/facilities.json (run from repo root)\n";
        return 1;
    }

    testBasicCompaction();
    testWestBoundaryAndCornerPortGuard();
    testPylonPowerPullAlong();
    testValleyIOConstraints();
    testWolongDepotBusCoupling();
    testPerimeterEastBeltPreservation();
    testFastInProgressZeroMoveFastPath();
    testFastInProgressCompactsSlack();
    testGameDataV15AndTransportPorts();
    testGameDataLocalization();
    testLayoutDiagnostics();
    testTransportIsolationAndConnectionValidation();
    testPipeOverBeltDualLayerRouting();
    testMixedBeltAndPipeLPCompaction();
    testWolongMultiHopBusChainAndOrientation();
    testWolongLoaderSpanningMultipleBusNodes();
    testWolongExteriorWaterDockingAndLP();
    testWolongUndergroundConduitFreeWithConstraints();
    testValleyIVBlocksWolongAndFluidFacilities();
    testPinnedFacilityPreservation();
    testAutoPylonManagement();
    testWolongDepotBusPortMobilityAndClusterTranslation();

    std::cout << "All CompactorLP unit tests PASSED!\n";
    return 0;
}
