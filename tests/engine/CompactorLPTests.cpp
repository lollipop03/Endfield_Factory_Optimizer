/**
 * @file CompactorLPTests.cpp
 * @brief Deterministic unit tests for constraint-aware CompactorLP (Final & FastInProgress modes).
 */

#include "core/FacilityNode.h"
#include "core/GameData.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include "optimizer/CompactorLP.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/Router.h"
#include "optimizer/StateHelpers.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(cond)                                                                                   \
    do {                                                                                              \
        if (!(cond)) {                                                                                \
            std::cerr << "CHECK failed at " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n";    \
            std::exit(1);                                                                             \
        }                                                                                             \
    } while (0)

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
    CHECK(calcOverlapArea(nodes) == 0);
    for (const auto& n : nodes) {
        CHECK(n.x >= 0 && n.y >= 0);
        CHECK(n.x + n.getW() <= gridW && n.y + n.getH() <= gridH);
    }
    CHECK(calcPowerPenalty(nodes) == 0);
    CHECK(calcIOLinePenalty(nodes, ioCfg) == 0);
    auto routes = Router::routeAll(nodes, nets, gridW, gridH, 10.0f, enableDynamicPorts, nullptr);
    CHECK(areAllRoutesValid(routes, nets.size()));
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

    CHECK(calcIOLinePenalty(nodes, &io) == 0);
    CHECK(calcPowerPenalty(nodes) == 0);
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
    CHECK(calcIOLinePenalty(nodes, &io) == 0);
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
    testTransportIsolationAndConnectionValidation();
    testPipeOverBeltDualLayerRouting();
    testMixedBeltAndPipeLPCompaction();

    std::cout << "All CompactorLP unit tests PASSED!\n";
    return 0;
}
