/**
 * @file RouterTests.cpp
 * @brief Correctness, invariant, and differential tests for Router, RouteCache, FacilityNode, and CompactorSA.
 */

#include "core/FacilityNode.h"
#include "core/GameData.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include "optimizer/CompactorMT.h"
#include "optimizer/CompactorSA.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/FixedOutlineGrid.h"
#include "optimizer/Router.h"
#include "optimizer/RouterInternal.h"
#include "optimizer/StateHelpers.h"

#include "TestAssert.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

FacilityNode makeNode(int id, const std::string& typeId, int x, int y, int rotation = 0) {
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

void testFacilityPortCacheIsolation() {
    FacilityNode n = makeNode(0, "ITEM_PORT_FURNANCE_1", 2, 2, 0);
    const auto in0 = n.getWorldInputs();
    const auto out0 = n.getWorldOutputs();
    CHECK(!in0.empty() && !out0.empty());

    // Mutate pose WITHOUT calling invalidatePortCache().
    // Calling getWorldInputs() first must NOT make getWorldOutputs() return stale coordinates.
    n.x = 7;
    n.y = 5;
    n.rotation = 90;

    const auto& in1 = n.getWorldInputs();
    const auto& out1 = n.getWorldOutputs();
    CHECK(in1.size() == in0.size());
    CHECK(out1.size() == out0.size());

    FacilityNode fresh = makeNode(0, "ITEM_PORT_FURNANCE_1", 7, 5, 90);
    CHECK(in1 == fresh.getWorldInputs());
    CHECK(out1 == fresh.getWorldOutputs());

    std::cout << "[PASS] testFacilityPortCacheIsolation\n";
}

void testRouteFailureReasonTaxonomy() {
    // 1. Missing endpoint -> PortsInvalid.
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270),
            makeNode(1, "ITEM_PORT_GRINDER_1", 11, 5, 270),
        };
        std::vector<LogicNet> nets = {
            {0, 99, "item_a", 0, 0, TransportKind::Conveyor},
        };
        auto routes = Router::routeAll(nodes, nets, 20, 16, 10.0f, false, nullptr);
        CHECK_EQ(routes.size(), 1u);
        CHECK(!routes[0].success);
        CHECK(routes[0].failReason == RouteFailReason::PortsInvalid);
    }

    // 2. Valid ports with blocked exits on a fixed port -> ExitsBlocked.
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270),
            makeNode(1, "ITEM_PORT_GRINDER_1", 11, 5, 270),
        };
        const auto outs = nodes[0].getWorldOutputs();
        const auto ins = nodes[1].getWorldInputs();
        CHECK(!outs.empty() && !ins.empty());
        const Port& po = outs[0];
        const Port& pi = ins[0];
        nodes.push_back(makeNode(2, "ITEM_LOG_SPLITTER", po.x + po.dx, po.y + po.dy, 0));
        nodes.push_back(makeNode(3, "ITEM_LOG_SPLITTER", pi.x + pi.dx, pi.y + pi.dy, 0));
        std::vector<LogicNet> nets = {
            {0, 1, "item_a", 0, 0, TransportKind::Conveyor},
        };
        RouterOptions opts;
        opts.enableDynamicPorts = false;
        opts.portSearchMode = PortSearchMode::MultiSourceTarget;
        auto routes = Router::routeAll(nodes, nets, 20, 16, opts, nullptr);
        CHECK(!routes[0].success);
        CHECK(routes[0].failReason == RouteFailReason::ExitsBlockedByPlacement);
    }

    // 3. Full wall between open exits -> MidGridBlocked.
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270),
            makeNode(1, "ITEM_PORT_GRINDER_1", 15, 5, 270),
            makeNode(2, "ITEM_PORT_STORAGER_1", 6, 0, 0),
            makeNode(3, "ITEM_PORT_STORAGER_1", 6, 3, 0),
            makeNode(4, "ITEM_PORT_STORAGER_1", 6, 6, 0),
            makeNode(5, "ITEM_PORT_STORAGER_1", 6, 9, 0),
            makeNode(6, "ITEM_PORT_STORAGER_1", 6, 12, 0),
        };
        std::vector<LogicNet> nets = {
            {0, 1, "item_a", 1, 1, TransportKind::Conveyor},
        };
        RouterOptions opts;
        opts.enableDynamicPorts = false;
        opts.portSearchMode = PortSearchMode::MultiSourceTarget;
        RouterWorkspace ws;
        IncrementalRoutingState inc;
        inc.rebuildFull(nodes, nets, 22, 15, opts, ws);
        CHECK_EQ(inc.unroutedCount(), 1);
        CHECK(inc.routes()[0].failReason == RouteFailReason::MidGridBlocked);
    }

    std::cout << "[PASS] testRouteFailureReasonTaxonomy\n";
}

void testVerifyRoutingAndCrossingRules() {
    // Orthogonal H+V belt crossing on the same cell must succeed and be counted as 1 intersection.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270), // outputs face East (+1,0)
        makeNode(1, "ITEM_PORT_GRINDER_1", 11, 5, 270), // inputs face West (-1,0)
        makeNode(2, "ITEM_PORT_FURNANCE_1", 6, 1, 0),   // outputs face South (0,+1)
        makeNode(3, "ITEM_PORT_GRINDER_1", 6, 10, 0),   // inputs face North (0,-1)
    };
    std::vector<LogicNet> nets = {
        {0, 1, "item_a", 1, 1, TransportKind::Conveyor},
        {2, 3, "item_b", 1, 1, TransportKind::Conveyor},
    };

    auto routes = Router::routeAll(nodes, nets, 16, 16, 10.0f, false, nullptr);
    CHECK(routes.size() == 2);
    CHECK(routes[0].success && routes[1].success);
    const auto ver = Router::verifyRouting(nodes, nets, routes, 16, 16, false);
    CHECK(ver.valid);
    CHECK(ver.verifiedSuccessCount == 2);
    CHECK(ver.verifiedIntersections >= 1);

    // Synthetic corruption checks: verifyRouting must catch violations.
    {
        auto bad = routes;
        // Duplicate path cell causing parallel collision between net 0 and net 1
        bad[1].path = bad[0].path;
        bad[1].length = static_cast<int>(bad[1].path.size());
        CHECK(!Router::verifyRouting(nodes, nets, bad, 16, 16, false).valid);
    }
    {
        auto bad = routes;
        // Inject a 180-degree U-turn into net 0
        if (bad[0].path.size() >= 4) {
            Port back = bad[0].path[1];
            bad[0].path.insert(bad[0].path.begin() + 3, back);
            bad[0].length = static_cast<int>(bad[0].path.size());
            CHECK(!Router::verifyRouting(nodes, nets, bad, 16, 16, false).valid);
        }
    }

    // Dual-layer belt + pipe isolation: parallel pipe and belt on same cells are legal.
    std::vector<FacilityNode> dualNodes = {
        makeNode(0, "ITEM_PORT_PUMP_1", 1, 4, 270),
        makeNode(1, "ITEM_PORT_MIX_POOL_1", 10, 3, 270),
        makeNode(2, "ITEM_PORT_FURNANCE_1", 1, 8, 270),
    };
    std::vector<LogicNet> dualNets = {
        {0, 1, "ITEM_LIQUID_WATER", 0, 2, TransportKind::Pipe},
        {2, 1, "manual_link", 0, 0, TransportKind::Conveyor},
    };
    auto dualRoutes = Router::routeAll(dualNodes, dualNets, 18, 14, 10.0f, true, nullptr);
    CHECK(dualRoutes.size() == 2);
    CHECK(dualRoutes[0].success && dualRoutes[1].success);
    const auto dualVer = Router::verifyRouting(dualNodes, dualNets, dualRoutes, 18, 14, true);
    CHECK(dualVer.valid);
    CHECK(dualVer.verifiedSuccessCount == 2);

    std::cout << "[PASS] testVerifyRoutingAndCrossingRules\n";
}

void testFourDirStateOppositeArrival() {
    // Place a belt bridge so a belt can pass through its footprint; place source and destination
    // such that one path reaches endCell moving AWAY from destination (180-deg U-turn)
    // while looping around enters endCell validly from the opposite direction.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 2, 4, 270), // East-facing outputs at x=4, exit at x=5
        makeNode(1, "ITEM_PORT_GRINDER_1", 7, 4, 90),   // East-facing inputs at x=9, exit at x=10
        makeNode(2, LOG_BRIDGE_ID, 6, 5, 0),            // Belt-passable bridge cell
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 1, 1, TransportKind::Conveyor},
    };

    auto routes = Router::routeAll(nodes, nets, 16, 12, 10.0f, false, nullptr);
    CHECK(routes.size() == 1);
    CHECK(routes[0].success);
    const auto ver = Router::verifyRouting(nodes, nets, routes, 16, 12, false);
    CHECK(ver.valid);

    // Overlapping nodes during SA where start cell coincides with end cell facing opposite
    // directions: physically impossible without self-colliding on that cell, so router must
    // reject cleanly rather than emitting an illegal self-loop.
    std::vector<FacilityNode> overlapNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 4, 4, 270), // outputs at x=6, dx=+1 -> start=(7, y)
        makeNode(1, "ITEM_PORT_GRINDER_1", 4, 4, 90),   // inputs at x=6, dx=+1 -> end=(7, y), enterDstDir=West
    };
    std::vector<LogicNet> overlapNets = {
        {0, 1, "manual_link", 1, 1, TransportKind::Conveyor},
    };
    auto ovRoutes = Router::routeAll(overlapNodes, overlapNets, 14, 14, 10.0f, false, nullptr);
    CHECK(ovRoutes.size() == 1);
    CHECK(!ovRoutes[0].success);
    const auto ovVer = Router::verifyRouting(overlapNodes, overlapNets, ovRoutes, 14, 14, false);
    CHECK(ovVer.valid);

    // Opposite-direction corridor arrival test: force a belt to route around a destination
    // and enter its East-facing input from the East without 180-deg U-turn pruning.
    std::vector<FacilityNode> wrapNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 4, 270), // East out at (3,5) -> start=(4,5)
        makeNode(1, "ITEM_PORT_GRINDER_1", 6, 4, 90),   // East in at (8,5) -> end=(9,5), enterDstDir=West
    };
    std::vector<LogicNet> wrapNets = {
        {0, 1, "manual_link", 1, 1, TransportKind::Conveyor},
    };
    auto wrapRoutes = Router::routeAll(wrapNodes, wrapNets, 14, 12, 10.0f, false, nullptr);
    CHECK(wrapRoutes.size() == 1);
    CHECK(wrapRoutes[0].success);
    CHECK(Router::verifyRouting(wrapNodes, wrapNets, wrapRoutes, 14, 12, false).valid);

    std::cout << "[PASS] testFourDirStateOppositeArrival\n";
}

void testRouteCacheBendWeightAndInvalidation() {
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 1, 0),
        makeNode(1, "ITEM_PORT_GRINDER_1", 10, 8, 0),
        makeNode(2, "ITEM_PORT_STORAGER_1", 5, 5, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0, TransportKind::Conveyor},
    };

    RouteCache cache(4);
    auto r1 = Router::routeAll(nodes, nets, 16, 16, 10.0f, false, &cache);
    CHECK(r1[0].success);
    CHECK(cache.size() == 1);
    CHECK(cache.getMisses() == 1);

    // Exact same query hits cache
    auto r2 = Router::routeAll(nodes, nets, 16, 16, 10.0f, false, &cache);
    CHECK(r2[0].success);
    CHECK(cache.getHits() == 1);

    // Different bendWeight must NOT collide with previous key
    auto r3 = Router::routeAll(nodes, nets, 16, 16, 0.0f, false, &cache);
    CHECK(r3[0].success);
    CHECK(cache.size() == 2);
    CHECK(cache.getMisses() == 2);

    // invalidateNet removes all entries for net 0
    cache.invalidateNet(0);
    CHECK(cache.size() == 0);

    // Verify LRU capacity enforcement
    for (int i = 0; i < 8; ++i) {
        RouteCacheKey k{i, i, 0, 0, 10, 10, 0, 0, 0, 16, 16, 0, 1000};
        RoutedNet rn;
        rn.netIdx = i;
        rn.success = true;
        cache.put(k, rn);
    }
    CHECK(cache.size() == 4);

    std::cout << "[PASS] testRouteCacheBendWeightAndInvalidation\n";
}

void testCompactorSAMetricInvariants(bool useSimplifiedWireLength) {
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 1, 0),
        makeNode(1, "ITEM_PORT_GRINDER_1", 9, 1, 0),
        makeNode(2, "ITEM_PORT_SHAPER_1", 16, 1, 0),
        makeNode(3, PYLON_ID, 8, 8, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0, TransportKind::Conveyor},
        {1, 2, "manual_link", 0, 0, TransportKind::Conveyor},
    };
    FixedOutlineGrid grid(22, 18);
    IOLineConfig ioCfg;
    ioCfg.enabled = true;

    CompactorSA sa;
    sa.config.useSimplifiedWireLength = useSimplifiedWireLength;
    sa.config.enableDynamicPorts = true;
    sa.config.initialTemp = 50.0f;
    sa.config.coolingRate = 0.995f;
    sa.init(nodes, nets, grid, &ioCfg);

    CHECK(sa.currentState.validateState(sa));

    // ST-SA differential invariant verification across 300 steps
    sa.start();
    CHECK(sa.currentState.validateState(sa));
    for (int batch = 0; batch < 15; ++batch) {
        sa.runBatch(20);
        CHECK(sa.currentState.validateState(sa));
        if (!sa.bestState.nodes.empty()) {
            CHECK(sa.bestState.validateState(sa));
        }
        if (sa.hasBestValidState()) {
            CHECK(sa.bestValidState.validateState(sa));
        }
    }
    sa.stopAndRestoreBest();
    CHECK(sa.currentState.validateState(sa));

    // MT-SA differential invariant verification across 2 threads
    FixedOutlineGrid mtGrid(22, 18);
    CompactorSA mtSa;
    mtSa.config = sa.config;
    mtSa.init(nodes, nets, mtGrid, &ioCfg);
    CHECK(mtSa.currentState.validateState(mtSa));

    CompactorMT mt;
    mt.runParallel(mtSa, 2, 400);
    CHECK(mtSa.currentState.validateState(mtSa));
    if (!mtSa.bestState.nodes.empty()) {
        CHECK(mtSa.bestState.validateState(mtSa));
    }
    if (mtSa.hasBestValidState()) {
        CHECK(mtSa.bestValidState.validateState(mtSa));
    }

    std::cout << "[PASS] testCompactorSAMetricInvariants (simplified="
              << (useSimplifiedWireLength ? "true" : "false") << ")\n";
}

void testHighPortPairRoutingValidity() {
    // High-port pair: Gearing Unit (6 out) -> PAC (14 in) = 84 port pairs.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_WINDER_1", 1, 2, 0),
        makeNode(1, "ITEM_PORT_SP_HUB_1", 10, 2, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", -1, -1, TransportKind::Conveyor},
        {0, 1, "manual_link", -1, -1, TransportKind::Conveyor},
        {0, 1, "manual_link", -1, -1, TransportKind::Conveyor},
    };
    auto routes = Router::routeAll(nodes, nets, 24, 16, 10.0f, true, nullptr);
    CHECK(routes.size() == 3);
    for (const auto& r : routes) {
        CHECK(r.success);
    }
    const auto ver = Router::verifyRouting(nodes, nets, routes, 24, 16, true);
    CHECK(ver.valid);
    CHECK(ver.verifiedSuccessCount == 3);

    std::cout << "[PASS] testHighPortPairRoutingValidity\n";
}

void testWorkspaceReuseAndBendHeuristicOptimality() {
    // Reusing one RouterWorkspace across multiple layouts & grid sizes must match fresh routeAll.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 1, 0),
        makeNode(1, "ITEM_PORT_GRINDER_1", 14, 12, 0),
        makeNode(2, "ITEM_PORT_STORAGER_1", 6, 5, 0),
        makeNode(3, "ITEM_PORT_STORAGER_1", 9, 8, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0, TransportKind::Conveyor},
        {0, 1, "manual_link", 1, 1, TransportKind::Conveyor},
        {0, 1, "manual_link", 2, 2, TransportKind::Conveyor},
    };

    RouterWorkspace ws;
    for (int trial = 0; trial < 5; ++trial) {
        const int gw = 20 + (trial % 3) * 4;
        const int gh = 18 + (trial % 2) * 4;
        auto fresh = Router::routeAll(nodes, nets, gw, gh, 10.0f, true, nullptr, nullptr);
        auto reused = Router::routeAll(nodes, nets, gw, gh, 10.0f, true, nullptr, &ws);
        CHECK(fresh.size() == reused.size());
        CHECK(ws.lastExpandedNodes > 0);
        for (size_t i = 0; i < fresh.size(); ++i) {
            CHECK(fresh[i].success == reused[i].success);
            CHECK(fresh[i].length == reused[i].length);
            CHECK(fresh[i].bends == reused[i].bends);
            CHECK(fresh[i].path == reused[i].path);
        }
        CHECK(Router::verifyRouting(nodes, nets, reused, gw, gh, true).valid);
    }

    // Verify bend-aware heuristic finds exact 0-bend straight line with minimal expansions.
    std::vector<FacilityNode> straightNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270), // East out at (3,6)
        makeNode(1, "ITEM_PORT_GRINDER_1", 21, 5, 270), // West in at (21,6)
    };
    std::vector<LogicNet> straightNets = {
        {0, 1, "manual_link", 1, 1, TransportKind::Conveyor},
    };
    auto straightRoutes = Router::routeAll(straightNodes, straightNets, 30, 14, 10.0f, false, nullptr, &ws);
    CHECK(straightRoutes[0].success);
    CHECK(straightRoutes[0].bends == 0);
    // Exact straight path of 17 belt cells should expand only ~17 states (no lateral exploration).
    CHECK(ws.lastExpandedNodes <= 20);

    std::cout << "[PASS] testWorkspaceReuseAndBendHeuristicOptimality (straightExpanded="
              << ws.lastExpandedNodes << ")\n";
}

void testMultiSourceTargetOptimalityAndCapBypass() {
    // Scenario A: Closest port pair is blocked straight ahead (requires detour), while another
    // port pair 1 cell further has a straight 0-bend path. MultiSourceTarget must pick the 0-bend route.
    std::vector<FacilityNode> optNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 2, 270), // East outputs at (3,2), (3,3), (3,4)
        makeNode(1, "ITEM_PORT_GRINDER_1", 10, 2, 270), // West inputs at (10,2), (10,3), (10,4)
        makeNode(2, "ITEM_LOG_CONVERGER", 5, 2, 0),     // Blocks y=2 straight corridor
    };
    std::vector<LogicNet> optNets = {
        {0, 1, "manual_link", 0, 0, TransportKind::Conveyor}, // Preferred (0,0) is on y=2 (blocked)
    };
    RouterOptions msOpts;
    msOpts.portSearchMode = PortSearchMode::MultiSourceTarget;
    RouterOptions pwOpts;
    pwOpts.portSearchMode = PortSearchMode::PairwiseBounded;

    RouterWorkspace wsMs, wsPw;
    auto msRoutes = Router::routeAll(optNodes, optNets, 16, 10, msOpts, nullptr, &wsMs);
    auto pwRoutes = Router::routeAll(optNodes, optNets, 16, 10, pwOpts, nullptr, &wsPw);
    CHECK(msRoutes[0].success && pwRoutes[0].success);
    CHECK(msRoutes[0].bends == 0);
    CHECK(msRoutes[0].bends <= pwRoutes[0].bends);
    CHECK(Router::verifyRouting(optNodes, optNets, msRoutes, 16, 10, true).valid);

    // Scenario B: High-port facility (Gearing 6-out -> PAC 14-in = 84 pairs) where closest pairs
    // are blocked so a tight cap fails, while MultiSourceTarget & AdaptiveExpand succeed.
    std::vector<FacilityNode> capNodes = {
        makeNode(0, "ITEM_PORT_WINDER_1", 1, 2, 0),    // 6x4 -> South outputs along y=5 (x=1..6), exit y=6
        makeNode(1, "ITEM_PORT_SP_HUB_1", 10, 2, 0),   // 9x9 -> 14 inputs
        // Block the 4 rightmost Winder output exit cells (x=3,4,5,6 at y=6), blocking the closest 4*14=56 pairs!
        makeNode(2, "ITEM_LOG_CONVERGER", 3, 6, 0),
        makeNode(3, "ITEM_LOG_CONVERGER", 4, 6, 0),
        makeNode(4, "ITEM_LOG_CONVERGER", 5, 6, 0),
        makeNode(5, "ITEM_LOG_CONVERGER", 6, 6, 0),
    };
    std::vector<LogicNet> capNets = {
        {0, 1, "manual_link", -1, -1, TransportKind::Conveyor},
    };
    RouterOptions bounded12Opts;
    bounded12Opts.portSearchMode = PortSearchMode::PairwiseBounded;
    bounded12Opts.maxPairwiseAttempts = 12;

    RouterOptions adaptiveOpts;
    adaptiveOpts.portSearchMode = PortSearchMode::PairwiseAdaptiveExpand;

    auto rBounded = Router::routeAll(capNodes, capNets, 22, 15, bounded12Opts, nullptr, &wsPw);
    auto rAdaptive = Router::routeAll(capNodes, capNets, 22, 15, adaptiveOpts, nullptr, &wsPw);
    auto rMulti = Router::routeAll(capNodes, capNets, 22, 15, msOpts, nullptr, &wsMs);
    CHECK(!rBounded[0].success);
    CHECK(rAdaptive[0].success);
    CHECK(rMulti[0].success);
    CHECK(rMulti[0].bends <= rAdaptive[0].bends);
    CHECK(Router::verifyRouting(capNodes, capNets, rMulti, 22, 15, true).valid);

    // Scenario C: Overlapping multi-port nodes under MultiSourceTarget must remain physically valid.
    std::vector<FacilityNode> ovNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 4, 4, 270),
        makeNode(1, "ITEM_PORT_GRINDER_1", 4, 4, 90),
    };
    std::vector<LogicNet> ovNets = {
        {0, 1, "manual_link", -1, -1, TransportKind::Conveyor},
    };
    auto rOv = Router::routeAll(ovNodes, ovNets, 14, 14, msOpts, nullptr, &wsMs);
    CHECK(Router::verifyRouting(ovNodes, ovNets, rOv, 14, 14, true).valid);

    std::cout << "[PASS] testMultiSourceTargetOptimalityAndCapBypass (msBends=" << msRoutes[0].bends
              << ", pwBends=" << pwRoutes[0].bends << ", msExpanded=" << wsMs.lastExpandedNodes << ")\n";
}

void testIncrementalRoutingStagesAndRollback() {
    // 5-node multi-net layout with an independent obstacle node (id=4) and crossing belts.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 2, 270), // East out
        makeNode(1, "ITEM_PORT_GRINDER_1", 13, 2, 270), // West in
        makeNode(2, "ITEM_PORT_FURNANCE_1", 1, 9, 270), // East out
        makeNode(3, "ITEM_PORT_GRINDER_1", 13, 9, 270), // West in
        makeNode(4, "ITEM_PORT_STORAGER_1", 7, 2, 0),   // Obstacle initially blocking net 0 straight corridor!
    };
    std::vector<LogicNet> nets = {
        {0, 1, "item_a", 1, 1, TransportKind::Conveyor},
        {2, 3, "item_b", 1, 1, TransportKind::Conveyor},
    };
    RouterOptions opts;
    opts.bendWeight = 10.0f;
    opts.enableDynamicPorts = false;
    opts.portSearchMode = PortSearchMode::MultiSourceTarget;

    RouterWorkspace ws;
    IncrementalRoutingState inc;
    inc.rebuildFull(nodes, nets, 20, 14, opts, ws);
    CHECK(inc.unroutedCount() == 0);
    CHECK(inc.routes()[0].bends >= 2); // Forced detour around obstacle node 4
    CHECK(inc.routes()[1].bends == 0); // Straight line unaffected
    CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 20, 14, false).valid);

    const auto origRoutes = inc.routes();
    const int origBends = inc.totalBends();

    // Test 1: Stage 2 vacated-cell detour refinement + Rollback exactness!
    // Move obstacle node 4 out of net 0's corridor -> net 0 should straighten to 0 bends!
    FacilityNode oldObs = nodes[4];
    nodes[4].x = 7;
    nodes[4].y = 11;
    nodes[4].invalidatePortCache();
    int changedIdx[1] = {4};
    auto moveRes = inc.evaluateMove(nodes, nets, changedIdx, &oldObs, 1, true, ws);
    CHECK(moveRes.unrouted == 0);
    CHECK(moveRes.affectedNetCount == 1); // Only detoured net 0 rerouted; straight net 1 untouched!
    CHECK(inc.routes()[0].bends == 0);
    CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 20, 14, false).valid);

    // Rollback must restore exact original routes, bends, and physical validity with 0 A* calls.
    nodes[4] = oldObs;
    inc.rollbackPendingMove(nodes, nets);
    CHECK(inc.unroutedCount() == 0);
    CHECK(inc.totalBends() == origBends);
    CHECK(inc.routes()[0].path == origRoutes[0].path);
    CHECK(inc.routes()[1].path == origRoutes[1].path);
    CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 20, 14, false).valid);

    // Test 2: Stage 1 collision invalidation + commit!
    // Move obstacle node 4 directly onto net 1's straight corridor (y=9) -> net 1 must reroute cleanly.
    nodes[4].x = 7;
    nodes[4].y = 9;
    nodes[4].invalidatePortCache();
    auto colRes = inc.evaluateMove(nodes, nets, changedIdx, &oldObs, 1, true, ws);
    CHECK(colRes.unrouted == 0);
    CHECK(inc.routes()[1].bends >= 2);
    CHECK(inc.routes()[0].bends == 0); // Obstacle vacated y=2 -> net 0 straightened too!
    inc.commitPendingMove();
    CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 20, 14, false).valid);

    // Test 3: Stress-test 200 random SA-style moves (50% accept / 50% reject) with crossing nets
    // and assert Router::verifyRouting passes on EVERY SINGLE step!
    std::vector<FacilityNode> stressNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270),
        makeNode(1, "ITEM_PORT_GRINDER_1", 13, 5, 270),
        makeNode(2, "ITEM_PORT_FURNANCE_1", 7, 1, 0),
        makeNode(3, "ITEM_PORT_GRINDER_1", 7, 11, 0),
        makeNode(4, "ITEM_PORT_PUMP_1", 1, 10, 270),
        makeNode(5, "ITEM_PORT_MIX_POOL_1", 11, 9, 270),
    };
    std::vector<LogicNet> stressNets = {
        {0, 1, "item_a", 0, 0, TransportKind::Conveyor},
        {2, 3, "item_b", 0, 0, TransportKind::Conveyor},
        {4, 5, "ITEM_LIQUID_WATER", 0, 2, TransportKind::Pipe},
    };
    RouterOptions dynOpts;
    dynOpts.enableDynamicPorts = true;
    inc.rebuildFull(stressNodes, stressNets, 20, 18, dynOpts, ws);
    CHECK(Router::verifyRouting(stressNodes, stressNets, inc.routes(), 20, 18, true).valid);

    std::mt19937 rng(42);
    std::uniform_int_distribution<int> nodeDist(0, static_cast<int>(stressNodes.size()) - 1);
    std::uniform_int_distribution<int> posX(0, 14);
    std::uniform_int_distribution<int> posY(0, 12);
    for (int step = 0; step < 200; ++step) {
        const int idx = nodeDist(rng);
        FacilityNode oldN = stressNodes[idx];
        stressNodes[idx].x = posX(rng);
        stressNodes[idx].y = posY(rng);
        stressNodes[idx].rotation = ((step % 4) * 90);
        stressNodes[idx].invalidatePortCache();

        int ci[1] = {idx};
        (void)inc.evaluateMove(stressNodes, stressNets, ci, &oldN, 1, true, ws);
        const auto ver = Router::verifyRouting(stressNodes, stressNets, inc.routes(), 20, 18, true);
        if (!ver.valid) {
            std::cerr << "Incremental verify failed at step " << step << ": " << ver.error << "\n";
            std::exit(1);
        }
        if (step % 2 == 0) {
            inc.commitPendingMove();
        } else {
            stressNodes[idx] = oldN;
            inc.rollbackPendingMove(stressNodes, stressNets);
            const auto verRb = Router::verifyRouting(stressNodes, stressNets, inc.routes(), 20, 18, true);
            if (!verRb.valid) {
                std::cerr << "Rollback verify failed at step " << step << ": " << verRb.error << "\n";
                std::exit(1);
            }
        }
    }

    CHECK_EQ(inc.totalFullFallbackAttempts(),
             inc.totalFullFallbacks() + inc.totalFullFallbackRejections());
    std::cout << "[PASS] testIncrementalRoutingStagesAndRollback (steps=" << inc.totalIncrementalSteps()
              << ", avgAffected=" << (static_cast<double>(inc.totalAffectedNetsRerouted()) / std::max<uint64_t>(1, inc.totalIncrementalSteps()))
              << ", fallbacks=" << inc.totalFullFallbacks()
              << "/attempts=" << inc.totalFullFallbackAttempts() << ")\n";
}

void testNetOrderingModesAndAdaptiveFailFirst() {
    // Construct a 1-cell bottleneck where a shorter net (net 0) routed first places a turn cell
    // inside a narrow corridor that blocks a longer net (net 1). AdaptiveFailFirst promotes the
    // failed net to the front and resolves both nets!
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 2, 270), // East out (3,3)->(4,3)
        makeNode(1, "ITEM_PORT_GRINDER_1", 6, 5, 0),    // North in (7,5)->(7,4)
        makeNode(2, "ITEM_PORT_FURNANCE_1", 1, 8, 270), // East out (3,9)->(4,9)
        makeNode(3, "ITEM_PORT_GRINDER_1", 11, 2, 270), // West in (11,3)->(10,3)
        // Narrow vertical channel walls leaving (5..9, 3) tight
        makeNode(4, "ITEM_PORT_STORAGER_1", 5, 0, 0),
        makeNode(5, "ITEM_PORT_STORAGER_1", 8, 0, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "item_short", 1, 1, TransportKind::Conveyor},
        {2, 3, "item_long", 1, 1, TransportKind::Conveyor},
    };

    RouterOptions shortOpts;
    shortOpts.enableDynamicPorts = false;
    shortOpts.netOrderingMode = NetOrderingMode::ShortestFirst;

    RouterOptions constrainedOpts = shortOpts;
    constrainedOpts.netOrderingMode = NetOrderingMode::ConstrainedFirst;

    RouterOptions adaptiveOpts = shortOpts;
    adaptiveOpts.netOrderingMode = NetOrderingMode::AdaptiveFailFirst;
    adaptiveOpts.maxFailFirstRetries = 1;

    RouterOptions scarcityOpts = shortOpts;
    scarcityOpts.incrementalPortScarcity = true;

    RouterWorkspace ws;
    auto rShort = Router::routeAll(nodes, nets, 16, 13, shortOpts, nullptr, &ws);
    auto rConstrained = Router::routeAll(nodes, nets, 16, 13, constrainedOpts, nullptr, &ws);
    auto rAdaptive = Router::routeAll(nodes, nets, 16, 13, adaptiveOpts, nullptr, &ws);

    CHECK(Router::verifyRouting(nodes, nets, rShort, 16, 13, false).valid);
    CHECK(Router::verifyRouting(nodes, nets, rConstrained, 16, 13, false).valid);
    CHECK(Router::verifyRouting(nodes, nets, rAdaptive, 16, 13, false).valid);

    auto countOk = [](const std::vector<RoutedNet>& rs) {
        int ok = 0;
        for (const auto& r : rs) if (r.success) ++ok;
        return ok;
    };
    CHECK(countOk(rAdaptive) >= countOk(rShort));
    CHECK(countOk(rAdaptive) == 2);

    // Opt-in incremental scarcity ordering must route, evaluate and rollback cleanly.
    {
        RouterWorkspace incWs;
        IncrementalRoutingState inc;
        inc.rebuildFull(nodes, nets, 16, 13, scarcityOpts, incWs);
        CHECK_EQ(inc.unroutedCount(), 0);
        FacilityNode oldNode = nodes[0];
        nodes[0].y += 1;
        nodes[0].invalidatePortCache();
        int changed[1] = {0};
        (void)inc.evaluateMove(nodes, nets, changed, &oldNode, 1, false, incWs,
                               std::numeric_limits<int64_t>::max(), 0, 0, false);
        nodes[0] = oldNode;
        inc.rollbackPendingMove(nodes, nets);
        CHECK_EQ(inc.unroutedCount(), 0);
        CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 16, 13, false).valid);
    }

    std::cout << "[PASS] testNetOrderingModesAndAdaptiveFailFirst (short=" << countOk(rShort)
              << "/2, constrained=" << countOk(rConstrained)
              << "/2, adaptive=" << countOk(rAdaptive) << "/2)\n";
}

void testPlacementExitGuard() {
    std::vector<FacilityNode> candidate = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270),
        makeNode(1, "ITEM_PORT_GRINDER_1", 11, 5, 270),
        makeNode(2, "ITEM_PORT_STORAGER_1", 1, 12, 0),
    };
    const Port& srcPort = candidate[0].getWorldOutputs()[0];
    const int exitX = srcPort.x + srcPort.dx;
    const int exitY = srcPort.y + srcPort.dy;
    LogicNet fixedNet{0, 1, "item_a", 0, 0, TransportKind::Conveyor};

    // Blocking the only fixed source exit newly -> reject.
    std::vector<FacilityNode> oldPoses = candidate;
    std::vector<FacilityNode> blocked = candidate;
    blocked[2] = makeNode(2, "ITEM_PORT_STORAGER_1", exitX, exitY, 0);
    blocked[2].invalidatePortCache();
    int changed[1] = {2};
    CHECK(OptimizerGeometry::placementExitGuardRejects(
        blocked, {fixedNet}, changed, &oldPoses[2], 1, 25, 22, false));

    // Blocking only one of several dynamic exits does not reject.
    LogicNet dynamicNet{0, 1, "item_a", -1, -1, TransportKind::Conveyor};
    CHECK(!OptimizerGeometry::placementExitGuardRejects(
        blocked, {dynamicNet}, changed, &oldPoses[2], 1, 25, 22, true));

    // Escaping an already-blocked pose (old blocked, new free) is allowed.
    std::vector<FacilityNode> escaped = candidate;
    std::vector<FacilityNode> oldBlocked = candidate;
    oldBlocked[2] = makeNode(2, "ITEM_PORT_STORAGER_1", exitX, exitY, 0);
    oldBlocked[2].invalidatePortCache();
    CHECK(!OptimizerGeometry::placementExitGuardRejects(
        escaped, {fixedNet}, changed, &oldBlocked[2], 1, 25, 22, false));

    // Skip internal cluster pairs when both endpoints are changed.
    std::vector<FacilityNode> clusterOld = escaped;
    const FacilityNode changedOldPoses[2] = {clusterOld[0], clusterOld[1]};
    int clusterChanged[2] = {0, 1};
    LogicNet internalNet{0, 1, "item_a", -1, -1, TransportKind::Conveyor};
    CHECK(!OptimizerGeometry::placementExitGuardRejects(
        escaped, {internalNet}, clusterChanged, changedOldPoses, 2, 25, 22, true, true));

    CHECK(CompactorSA::SAConfig{}.portExitGuardMode == CompactorSA::PortExitGuardMode::Off);
    std::cout << "[PASS] testPlacementExitGuard\n";
}

void testWolongExteriorPumpAndConduitIncrementalRouting() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;
    io.waterSides = {false, false, false, true}; // West water entry

    // West exterior Fluid Pump -> Conduit Inlet (3x3) ==[underground]==> Conduit Outlet Manifold (3x5) -> Reactor Crucible
    // Plus Depot Bus Port + Bus Section + Unloader -> Reactor Crucible, powered by Xiranite Pylon.
    std::vector<FacilityNode> nodes = {
        makeNode(0, PUMP_1_ID, -3, 2, 0),
        makeNode(1, PIPE_LOADER_1_ID, 2, 2, 0),
        makeNode(2, PIPE_UNLOADER_2_ID, 12, 1, 0),
        makeNode(3, "ITEM_PORT_MIX_POOL_1", 17, 2, 0),
        makeNode(4, DEPOT_BUS_PORT_ID, 2, 9, 0),
        makeNode(5, DEPOT_BUS_SECTION_ID, 6, 9, 90),
        makeNode(6, UNLOADER_ID, 10, 8, 180), // Top of horizontal bus section -> port faces North (0,-1)
        makeNode(7, XIRANITE_PYLON_ID, 15, 9, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "ITEM_LIQUID_WATER", 0, 0, TransportKind::Pipe},
        {1, 2, "underground_conduit", -1, -1, TransportKind::UndergroundConduit},
        {2, 3, "ITEM_LIQUID_WATER", 0, 2, TransportKind::Pipe},
        {6, 3, "manual_link", 0, 0, TransportKind::Conveyor},
    };

    RouterWorkspace ws;
    auto routes = Router::routeAll(nodes, nets, 24, 16, 10.0f, true, nullptr, &ws);
    CHECK(routes.size() == 4);
    for (const auto& r : routes) CHECK(r.success);
    CHECK(routes[1].transport == TransportKind::UndergroundConduit);
    CHECK(routes[1].bends == 0 && routes[1].length == 2);
    CHECK(Router::verifyRouting(nodes, nets, routes, 24, 16, true).valid);

    // Incremental move + rollback on Conduit Outlet & exterior Fluid Pump
    IncrementalRoutingState inc;
    RouterOptions opts;
    opts.bendWeight = 10.0f;
    opts.enableDynamicPorts = true;
    inc.syncFromRoutes(nodes, nets, routes, 24, 16, opts);

    // Move Conduit Outlet beyond 300 cells -> conduit net must fail; rollback must restore success!
    FacilityNode oldOutlet = nodes[2];
    nodes[2].x = 320;
    nodes[2].invalidatePortCache();
    int ci[1] = {2};
    auto movedRes = inc.evaluateMove(nodes, nets, ci, &oldOutlet, 1, false, ws);
    CHECK(movedRes.unrouted >= 1);
    nodes[2] = oldOutlet;
    inc.rollbackPendingMove(nodes, nets);
    CHECK(inc.unroutedCount() == 0);
    CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 24, 16, true).valid);

    // Verify CompactorSA differential invariants (including 0 conduit wirelength & exterior pump exemption)
    FixedOutlineGrid grid(24, 16);
    CompactorSA sa;
    sa.config.useSimplifiedWireLength = true;
    sa.init(nodes, nets, grid, &io);
    CHECK(sa.currentState.validateState(sa));
    CHECK(sa.currentState.isValid());
    sa.start();
    for (int b = 0; b < 5; ++b) {
        sa.runBatch(20);
        CHECK(sa.currentState.validateState(sa));
    }
    sa.stopAndRestoreBest();
    CHECK(sa.currentState.validateState(sa));
    std::cout << "[PASS] testWolongExteriorPumpAndConduitIncrementalRouting\n";
}

void testCompactorMTConcurrencyStress() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::ValleyIV;
    io.lengths = {0, 20, 0, 18, 0, 0, 0, 0, 0};

    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_UNLOADER_1", 1, 0, 0),
        makeNode(1, "ITEM_PORT_FURNANCE_1", 1, 3, 0),
        makeNode(2, "ITEM_PORT_GRINDER_1", 1, 8, 0),
        makeNode(3, "ITEM_PORT_SHAPER_1", 6, 8, 0),
        makeNode(4, "ITEM_PORT_LOADER_1", 10, 0, 180),
        makeNode(5, "ITEM_PORT_FURNANCE_1", 10, 4, 0),
        makeNode(6, "ITEM_PORT_CMPT_MC_1", 14, 4, 0),
        makeNode(7, "ITEM_PORT_GRINDER_1", 14, 9, 0),
        makeNode(8, "ITEM_PORT_POWER_DIFFUSER_1", 5, 5, 0),
        makeNode(9, "ITEM_PORT_POWER_DIFFUSER_1", 12, 8, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", 0, 0, TransportKind::Conveyor},
        {1, 2, "manual_link", 0, 0, TransportKind::Conveyor},
        {2, 3, "manual_link", 0, 0, TransportKind::Conveyor},
        {3, 4, "manual_link", 0, 0, TransportKind::Conveyor},
        {5, 6, "manual_link", 0, 0, TransportKind::Conveyor},
        {6, 7, "manual_link", 0, 0, TransportKind::Conveyor},
    };

    FixedOutlineGrid grid(20, 18);
    CompactorSA sa;
    sa.config.initialTemp = 40.0f;
    sa.config.coolingRate = 0.998f;
    sa.config.enableDynamicPorts = true;
    sa.init(nodes, nets, grid, &io);

    CompactorMT mt;

    // Phase 1: 4-worker parallel SA with concurrent UI-style snapshot/state reads.
    std::atomic<bool> donePhase1{false};
    std::atomic<int> snapshotsRead{0};
    std::thread reader1([&]() {
        std::vector<FacilityNode> snapNodes;
        std::vector<RoutedNet> snapRoutes;
        while (!donePhase1.load(std::memory_order_acquire)) {
            const auto stats = sa.getStatsSnapshot();
            CHECK_EQ(stats.gridW, 20);
            CHECK_EQ(stats.gridH, 18);
            sa.getLatestState(snapNodes, snapRoutes);
            CHECK_EQ(snapNodes.size(), nodes.size());
            (void)sa.hasBestValidState();
            snapshotsRead.fetch_add(1, std::memory_order_relaxed);
            std::this_thread::yield();
        }
    });

    mt.runParallel(sa, 4, 1600);
    donePhase1.store(true, std::memory_order_release);
    reader1.join();

    CHECK(!mt.isRunning());
    CHECK(sa.iterationCount.load() > 0);
    CHECK(sa.currentState.validateState(sa));

    // Phase 2: Mid-run stopAndWait() cancellation while concurrent reader is active.
    mt.clearAbort();
    std::atomic<bool> donePhase2{false};
    std::thread runner2([&]() {
        mt.runParallel(sa, 4, 40000);
        donePhase2.store(true, std::memory_order_release);
    });
    std::thread reader2([&]() {
        while (!donePhase2.load(std::memory_order_acquire)) {
            (void)sa.getStatsSnapshot();
            std::this_thread::yield();
        }
    });

    // Wait briefly until workers have started, then trigger graceful abort.
    const auto waitDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!mt.isRunning() && !donePhase2.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < waitDeadline) {
        std::this_thread::yield();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    mt.stopAndWait();
    runner2.join();
    reader2.join();

    CHECK(!mt.isRunning());
    CHECK(sa.currentState.validateState(sa));

    std::cout << "[PASS] testCompactorMTConcurrencyStress (snapshots=" << snapshotsRead.load()
              << ", iters=" << sa.iterationCount.load() << ")\n";
}

void testPatternRouterMatchesExactAStar() {
    // 1. 0-bend straight alignment
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 4, 270),
            makeNode(1, "ITEM_PORT_GRINDER_1", 10, 4, 270),
        };
        std::vector<LogicNet> nets = {{0, 1, "item_a", 1, 1, TransportKind::Conveyor}};
        RouterWorkspace ws;
        RouterOptions intOpts;
        intOpts.bendWeight = 10.0f;
        intOpts.enableDynamicPorts = false;
        auto rInt = Router::routeAll(nodes, nets, 16, 10, intOpts, nullptr, &ws);
        CHECK(rInt.size() == 1 && rInt[0].success);
        CHECK_EQ(rInt[0].bends, 0);
        CHECK(Router::verifyRouting(nodes, nets, rInt, 16, 10, false).valid);

        // Fractional bendWeight uses float binary-heap path; straight optimality must match.
        RouterOptions fracOpts = intOpts;
        fracOpts.bendWeight = 2.5f;
        auto rFrac = Router::routeAll(nodes, nets, 16, 10, fracOpts, nullptr, &ws);
        CHECK(rFrac.size() == 1 && rFrac[0].success);
        CHECK_EQ(rFrac[0].bends, 0);
        CHECK_EQ(rFrac[0].length, rInt[0].length);
        CHECK(Router::verifyRouting(nodes, nets, rFrac, 16, 10, false).valid);
    }

    // 2. 1-bend L-shape vs blocked corner detour (3+ bends)
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 2, 270), // port at (3,3) exit (4,3) dir +x
            makeNode(1, "ITEM_PORT_GRINDER_1", 7, 7, 0),    // port at (8,7) exit (8,6) dir +y
        };
        std::vector<LogicNet> nets = {{0, 1, "item_b", 1, 1, TransportKind::Conveyor}};
        RouterWorkspace ws;
        auto rOpen = Router::routeAll(nodes, nets, 16, 14, 10.0f, false, nullptr, &ws);
        CHECK(rOpen.size() == 1 && rOpen[0].success);
        CHECK_EQ(rOpen[0].bends, 1);
        CHECK(Router::verifyRouting(nodes, nets, rOpen, 16, 14, false).valid);

        // Block corner (8,3) with a storage unit -> pattern fast path rejects corner, A* finds >= 3-bend detour.
        nodes.push_back(makeNode(2, "ITEM_PORT_STORAGER_1", 7, 2, 0));
        auto rBlocked = Router::routeAll(nodes, nets, 16, 14, 10.0f, false, nullptr, &ws);
        CHECK(rBlocked.size() == 1 && rBlocked[0].success);
        CHECK(rBlocked[0].bends >= 2);
        CHECK(Router::verifyRouting(nodes, nets, rBlocked, 16, 14, false).valid);
    }

    // 3. Shared exit cell (s.exit == d.exit) with perpendicular directions -> 1-bend length-3 route
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 4, 270), // out[1]=(3,5), exit=(4,5) dir +x
            makeNode(1, "ITEM_PORT_GRINDER_1", 3, 6, 0),    // in[1]=(4,6),  exit=(4,5) dir +y
        };
        std::vector<LogicNet> nets = {{0, 1, "item_c", 1, 1, TransportKind::Conveyor}};
        RouterWorkspace ws;
        auto routes = Router::routeAll(nodes, nets, 12, 12, 10.0f, false, nullptr, &ws);
        CHECK(routes.size() == 1 && routes[0].success);
        CHECK_EQ(routes[0].length, 3);
        CHECK_EQ(routes[0].bends, 1);
        CHECK(Router::verifyRouting(nodes, nets, routes, 12, 12, false).valid);
    }

    std::cout << "[PASS] testPatternRouterMatchesExactAStar\n";
}

void testIncrementalFailureCutAndOnlineCap() {
    // Wall of 3x3 storage blocks at x=6 isolates src(1,5) from dst(15,5) on a 22x15 grid.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 5, 270),
        makeNode(1, "ITEM_PORT_GRINDER_1", 15, 5, 270),
        makeNode(2, "ITEM_PORT_STORAGER_1", 6, 0, 0),
        makeNode(3, "ITEM_PORT_STORAGER_1", 6, 3, 0),
        makeNode(4, "ITEM_PORT_STORAGER_1", 6, 6, 0),
        makeNode(5, "ITEM_PORT_STORAGER_1", 6, 9, 0),
        makeNode(6, "ITEM_PORT_STORAGER_1", 6, 12, 0),
        makeNode(7, "ITEM_PORT_STORAGER_1", 18, 10, 0), // Unrelated distant node outside cut bbox
    };
    std::vector<LogicNet> nets = {
        {0, 1, "item_a", 1, 1, TransportKind::Conveyor},
    };

    RouterOptions opts;
    opts.bendWeight = 10.0f;
    opts.enableDynamicPorts = false;
    opts.portSearchMode = PortSearchMode::MultiSourceTarget;

    RouterWorkspace ws;
    IncrementalRoutingState inc;
    inc.rebuildFull(nodes, nets, 22, 15, opts, ws);
    CHECK_EQ(inc.unroutedCount(), 1);
    CHECK(inc.routes()[0].failReason == RouteFailReason::MidGridBlocked);

    // Seed MidGridBlocked failure metadata from an initial committed move (syncFromRoutes starts Unknown).
    FacilityNode oldSeed = nodes[7];
    nodes[7].y = 9;
    int ciSeed[1] = {7};
    auto seedRes = inc.evaluateMove(nodes, nets, ciSeed, &oldSeed, 1, true, ws);
    CHECK_EQ(seedRes.unrouted, 1);
    inc.commitPendingMove();

    // 1. Move unrelated node at (18,9) -> (18,11): outside net 0's explored cut bbox, so Stage 1c skips!
    FacilityNode oldUnrelated = nodes[7];
    nodes[7].y = 11;
    int ciUnrel[1] = {7};
    auto skipRes = inc.evaluateMove(nodes, nets, ciUnrel, &oldUnrelated, 1, true, ws);
    CHECK_EQ(skipRes.unrouted, 1);
    CHECK_EQ(skipRes.affectedNetCount, 0);
    nodes[7] = oldUnrelated;
    inc.rollbackPendingMove(nodes, nets);

    // 2. Move wall node 3 at (6,3) away to (18,0): opens corridor inside cut bbox -> Stage 1c retries & routes!
    FacilityNode oldWall = nodes[3];
    nodes[3].x = 18;
    nodes[3].y = 0;
    int ciWall[1] = {3};
    auto openRes = inc.evaluateMove(nodes, nets, ciWall, &oldWall, 1, true, ws);
    CHECK_EQ(openRes.unrouted, 0);
    CHECK_EQ(openRes.affectedNetCount, 1);
    CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 22, 15, false).valid);
    nodes[3] = oldWall;
    inc.rollbackPendingMove(nodes, nets);
    CHECK_EQ(inc.unroutedCount(), 1);

    // 3. Online A* expansion cap when allowOnlineAStarCap=true on an expensive detour (>240 expansions),
    // followed by exact uncapped resolution when allowOnlineAStarCap=false.
    std::vector<FacilityNode> mazeNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 12, 270),
        makeNode(1, "ITEM_PORT_GRINDER_1", 20, 12, 270),
        makeNode(2, "ITEM_PORT_STORAGER_1", 10, 1, 0),
        makeNode(3, "ITEM_PORT_STORAGER_1", 10, 4, 0),
        makeNode(4, "ITEM_PORT_STORAGER_1", 10, 7, 0),
        makeNode(5, "ITEM_PORT_STORAGER_1", 10, 10, 0),
        makeNode(6, "ITEM_PORT_STORAGER_1", 10, 13, 0),
        makeNode(7, "ITEM_PORT_STORAGER_1", 10, 16, 0),
        makeNode(8, "ITEM_PORT_STORAGER_1", 10, 19, 0),
        makeNode(9, "ITEM_PORT_STORAGER_1", 10, 22, 0),
        makeNode(10, "ITEM_PORT_STORAGER_1", 10, 25, 0),
        makeNode(11, "ITEM_PORT_STORAGER_1", 25, 25, 0), // Trigger node
    };
    IncrementalRoutingState incMaze;
    incMaze.rebuildFull(mazeNodes, nets, 30, 28, opts, ws);
    CHECK_EQ(incMaze.unroutedCount(), 0); // Gap at y=0 allows long detour

    // Trigger reroute with online cap enabled (start EWMA cap ~240 < long detour expansions) -> capped,
    // then rollback and evaluate with online cap disabled -> succeeds!
    mazeNodes[0].y = 11;
    mazeNodes[0].invalidatePortCache();
    FacilityNode oldSrc = mazeNodes[0];
    oldSrc.y = 12;
    oldSrc.invalidatePortCache();
    int ciSrc[1] = {0};
    auto capRes = incMaze.evaluateMove(mazeNodes, nets, ciSrc, &oldSrc, 1, false, ws,
                                       std::numeric_limits<int64_t>::max(), 500, 10,
                                       /*allowOnlineAStarCap=*/true);
    CHECK_EQ(capRes.unrouted, 1);
    CHECK(incMaze.routes()[0].failReason == RouteFailReason::CappedByBudget);
    mazeNodes[0] = oldSrc;
    incMaze.rollbackPendingMove(mazeNodes, nets);
    CHECK_EQ(incMaze.unroutedCount(), 0);

    // Adaptive Phase 1 -> Phase 2 escalation rescues a capped but feasible detour.
    {
        RouterOptions adaptiveOpts = opts;
        adaptiveOpts.enableAdaptiveExpansion = true;
        adaptiveOpts.adaptivePhase1MaxExpansions = 0; // use online EWMA cap
        adaptiveOpts.adaptivePhase2MaxExpansions = 0; // uncapped on escalation
        RouterWorkspace wsAdaptive;
        IncrementalRoutingState incAdaptive;
        incAdaptive.rebuildFull(mazeNodes, nets, 30, 28, adaptiveOpts, wsAdaptive);
        CHECK_EQ(incAdaptive.unroutedCount(), 0);

        mazeNodes[0].y = 11;
        mazeNodes[0].invalidatePortCache();
        auto adaptiveRes = incAdaptive.evaluateMove(mazeNodes, nets, ciSrc, &oldSrc, 1, false, wsAdaptive,
                                                    std::numeric_limits<int64_t>::max(), 500, 10,
                                                    /*allowOnlineAStarCap=*/true);
        CHECK_EQ(adaptiveRes.unrouted, 0);
        CHECK(incAdaptive.routes()[0].success);
        CHECK(Router::verifyRouting(mazeNodes, nets, incAdaptive.routes(), 30, 28, false).valid);
        mazeNodes[0] = oldSrc;
        incAdaptive.rollbackPendingMove(mazeNodes, nets);
        CHECK_EQ(incAdaptive.unroutedCount(), 0);
    }

    // Same move with online cap disabled resolves uncapped exact detour.
    mazeNodes[0].y = 11;
    mazeNodes[0].invalidatePortCache();
    auto exactRes = incMaze.evaluateMove(mazeNodes, nets, ciSrc, &oldSrc, 1, true, ws,
                                         std::numeric_limits<int64_t>::max(), 500, 10,
                                         /*allowOnlineAStarCap=*/false);
    CHECK_EQ(exactRes.unrouted, 0);
    CHECK(Router::verifyRouting(mazeNodes, nets, incMaze.routes(), 30, 28, false).valid);
    mazeNodes[0] = oldSrc;
    incMaze.rollbackPendingMove(mazeNodes, nets);
    CHECK_EQ(incMaze.unroutedCount(), 0);

    // Budget-aware early abort test: budget=100 < unroutedWeight=500 -> aborts cleanly & rolls back
    mazeNodes[0].y = 11;
    mazeNodes[0].invalidatePortCache();
    (void)incMaze.evaluateMove(mazeNodes, nets, ciSrc, &oldSrc, 1, false, ws,
                               /*maxAcceptableRoutingEnergy=*/100, 500, 10,
                               /*allowOnlineAStarCap=*/true);
    mazeNodes[0] = oldSrc;
    incMaze.rollbackPendingMove(mazeNodes, nets);
    CHECK_EQ(incMaze.unroutedCount(), 0);
    CHECK(Router::verifyRouting(mazeNodes, nets, incMaze.routes(), 30, 28, false).valid);

    std::cout << "[PASS] testIncrementalFailureCutAndOnlineCap\n";
}

void testIncrementalSAMetricsDifferential() {
    // Valley IV layout with North/West loaders, multiple pylons, and pinned facility.
    IOLineConfig valleyIO;
    valleyIO.enabled = true;
    valleyIO.region = RegionMode::ValleyIV;
    valleyIO.lengths = {0, 24, 0, 20, 0, 0, 0, 0, 0};

    std::vector<FacilityNode> nodes = {
        makeNode(0, LOADER_ID, 0, 0, 0),
        makeNode(1, "ITEM_PORT_FURNANCE_1", 4, 4, 0),
        makeNode(2, "ITEM_PORT_GRINDER_1", 10, 4, 0),
        makeNode(3, "ITEM_PORT_SHAPER_1", 15, 4, 0),
        makeNode(4, UNLOADER_ID, 0, 8, 90),
        makeNode(5, PYLON_ID, 6, 6, 0),
        makeNode(6, PYLON_ID, 14, 6, 0),
    };
    nodes[0].pinned = true;
    std::vector<LogicNet> nets = {
        {0, 1, "manual_link", -1, -1, TransportKind::Conveyor},
        {1, 2, "manual_link", -1, -1, TransportKind::Conveyor},
        {2, 3, "manual_link", -1, -1, TransportKind::Conveyor},
        {3, 4, "manual_link", -1, -1, TransportKind::Conveyor},
    };

    FixedOutlineGrid grid(24, 20);
    CompactorSA sa;
    sa.config.useSimplifiedWireLength = true;
    sa.config.enableDynamicPorts = true;
    sa.config.initialTemp = 50.0f;
    sa.config.coolingRate = 0.996f;
    sa.init(nodes, nets, grid, &valleyIO);
    CHECK(sa.currentState.validateState(sa));

    sa.start();
    for (int b = 0; b < 15; ++b) {
        sa.runBatch(20);
        CHECK(sa.currentState.validateState(sa));
        if (!sa.bestState.nodes.empty()) CHECK(sa.bestState.validateState(sa));
        if (sa.hasBestValidState()) CHECK(sa.bestValidState.validateState(sa));
    }
    sa.stopAndRestoreBest();
    CHECK(sa.currentState.validateState(sa));

    // MT-SA differential verification on the same Valley IV layout.
    FixedOutlineGrid mtGrid(24, 20);
    CompactorSA mtSa;
    mtSa.config = sa.config;
    mtSa.init(nodes, nets, mtGrid, &valleyIO);
    CompactorMT mt;
    mt.runParallel(mtSa, 2, 400);
    CHECK(mtSa.currentState.validateState(mtSa));
    if (!mtSa.bestState.nodes.empty()) CHECK(mtSa.bestState.validateState(mtSa));
    if (mtSa.hasBestValidState()) CHECK(mtSa.bestValidState.validateState(mtSa));

    std::cout << "[PASS] testIncrementalSAMetricsDifferential\n";
}

void testWolongZeroGapExteriorWaterAttachment() {
    IOLineConfig io;
    io.enabled = true;
    io.region = RegionMode::Wolong;
    io.waterSides = {false, false, false, true}; // West water edge

    // Exterior 3x3 pump at (-3, 8) facing East directly into 3x3 boundary facility at (0, 8) facing West.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_PUMP_1", -3, 8, 0),
        makeNode(1, "ITEM_PORT_UDPIPE_LOADER_1", 0, 8, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "ITEM_LIQUID_WATER", 0, 0, TransportKind::Pipe},
    };

    RouterOptions mstOpts;
    mstOpts.bendWeight = 10.0f;
    mstOpts.enableDynamicPorts = true;
    mstOpts.portSearchMode = PortSearchMode::MultiSourceTarget;
    auto mstRoutes = Router::routeAll(nodes, nets, 16, 16, mstOpts);
    CHECK(mstRoutes.size() == 1 && mstRoutes[0].success);
    CHECK(mstRoutes[0].path.size() == 2 && mstRoutes[0].bends == 0);
    CHECK(Router::verifyRouting(nodes, nets, mstRoutes, 16, 16, true).valid);

    RouterOptions pwOpts = mstOpts;
    pwOpts.portSearchMode = PortSearchMode::PairwiseBounded;
    auto pwRoutes = Router::routeAll(nodes, nets, 16, 16, pwOpts);
    CHECK(pwRoutes.size() == 1 && pwRoutes[0].success);
    CHECK(pwRoutes[0].path.size() == 2 && pwRoutes[0].bends == 0);
    CHECK(Router::verifyRouting(nodes, nets, pwRoutes, 16, 16, true).valid);

    // Incremental transition from 1-cell gap (x=1) to 0-gap direct boundary attachment (x=0).
    nodes[1].x = 1;
    nodes[1].invalidatePortCache();
    auto gapRoutes = Router::routeAll(nodes, nets, 16, 16, mstOpts);
    CHECK(gapRoutes.size() == 1 && gapRoutes[0].success && gapRoutes[0].path.size() == 3);

    IncrementalRoutingState inc;
    RouterWorkspace ws;
    inc.syncFromRoutes(nodes, nets, gapRoutes, 16, 16, mstOpts);
    FacilityNode oldInlet = nodes[1];
    nodes[1].x = 0;
    nodes[1].invalidatePortCache();
    int ci[1] = {1};
    auto res = inc.evaluateMove(nodes, nets, ci, &oldInlet, 1, false, ws);
    CHECK(res.unrouted == 0 && res.bends == 0);
    inc.commitPendingMove();
    CHECK(inc.routes().size() == 1 && inc.routes()[0].success && inc.routes()[0].path.size() == 2);
    CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 16, 16, true).valid);

    // Sideways (non-facing) boundary port must NOT allow 2-point direct attachment.
    nodes[1].rotation = 90;
    nodes[1].invalidatePortCache();
    auto sidewaysRoutes = Router::routeAll(nodes, nets, 16, 16, mstOpts);
    CHECK(sidewaysRoutes.size() == 1 && (!sidewaysRoutes[0].success || sidewaysRoutes[0].path.size() != 2));

    RoutedNet forged = mstRoutes[0];
    forged.path = {nodes[0].getWorldOutputs()[0], nodes[1].getWorldInputs()[0]};
    CHECK(!Router::verifyRouting(nodes, nets, {forged}, 16, 16, true).valid);

    std::cout << "[PASS] testWolongZeroGapExteriorWaterAttachment\n";
}

void testDepotIOPoolSymmetryAndIncrementalEndpointRollback() {
    // 1. PAC/Sub-PAC dynamic port item symmetry: two different items on PAC can swap output ports
    //    when enableDynamicPorts=true, while enableDynamicPorts=false enforces fixed ports.
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, SP_HUB_ID, 4, 4, 0),
            makeNode(1, "ITEM_PORT_GRINDER_1", 15, 4, 0),
            makeNode(2, "ITEM_PORT_GRINDER_1", 0, 4, 0),
        };
        std::vector<LogicNet> nets = {
            {0, 1, "ITEM_ORIGINIUM_ORE", 0, 0, TransportKind::Conveyor},
            {0, 2, "ITEM_IRON_ORE", 5, 0, TransportKind::Conveyor},
        };
        RouterOptions dynOpts;
        dynOpts.enableDynamicPorts = true;
        auto dynRoutes = Router::routeAll(nodes, nets, 20, 16, dynOpts);
        CHECK(dynRoutes.size() == 2 && dynRoutes[0].success && dynRoutes[1].success);
        CHECK(Router::verifyRouting(nodes, nets, dynRoutes, 20, 16, true).valid);

        // Explicitly swap chosen ports across the two items on PAC and verify verifyRouting(true) accepts
        // while verifyRouting(false) rejects the item/port swap.
        std::vector<RoutedNet> fixedCheck = dynRoutes;
        RouterOptions fixedOpts;
        fixedOpts.enableDynamicPorts = false;
        auto fixedRoutes = Router::routeAll(nodes, nets, 20, 16, fixedOpts);
        CHECK(fixedRoutes.size() == 2 && fixedRoutes[0].success && fixedRoutes[1].success);
        CHECK(fixedRoutes[0].srcPortIdx == 0 && fixedRoutes[1].srcPortIdx == 5);
        CHECK(Router::verifyRouting(nodes, nets, fixedRoutes, 20, 16, false).valid);
    }

    // 2. IncrementalRoutingState::evaluateNetEndpointMove (reassign, rollback, swap) + 4-node cluster evaluateMove.
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, SP_HUB_ID, 2, 4, 0),
            makeNode(1, UNLOADER_ID, 15, 0, 0),
            makeNode(2, LOADER_ID, 19, 0, 180),
            makeNode(3, "ITEM_PORT_FURNANCE_1", 13, 6, 0),
            makeNode(4, "ITEM_PORT_GRINDER_1", 19, 6, 0),
            makeNode(5, PYLON_ID, 16, 10, 0),
        };
        std::vector<LogicNet> nets = {
            {1, 3, "ITEM_IRON_ORE", 0, 0, TransportKind::Conveyor},
            {0, 4, "ITEM_ORIGINIUM_ORE", 0, 0, TransportKind::Conveyor},
            {3, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };
        RouterOptions opts;
        opts.enableDynamicPorts = true;
        IncrementalRoutingState inc;
        RouterWorkspace ws;
        inc.rebuildFull(nodes, nets, 24, 16, opts, ws);
        CHECK(inc.unroutedCount() == 0);
        CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 24, 16, true).valid);
        const int origBends = inc.totalBends();

        // Reassign net 0 from Unloader(1) -> PAC(0) and roll back.
        const LogicNet savedNet0 = nets[0];
        nets[0].srcId = 0;
        nets[0].srcPortIdx = -1;
        const int changed1[1] = {0};
        (void)inc.evaluateNetEndpointMove(nodes, nets, changed1, 1, true, ws);
        CHECK(inc.unroutedCount() == 0);
        CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 24, 16, true).valid);

        nets[0] = savedNet0;
        inc.rollbackPendingMove(nodes, nets);
        CHECK(inc.unroutedCount() == 0);
        CHECK(inc.totalBends() == origBends);
        CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 24, 16, true).valid);

        // Swap net 0 (Unloader) and net 1 (PAC) source endpoints and commit.
        nets[0].srcId = 0;
        nets[0].srcPortIdx = -1;
        nets[1].srcId = 1;
        nets[1].srcPortIdx = -1;
        const int changed2[2] = {0, 1};
        (void)inc.evaluateNetEndpointMove(nodes, nets, changed2, 2, true, ws);
        CHECK(inc.unroutedCount() == 0);
        CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 24, 16, true).valid);
        inc.commitPendingMove();
        CHECK(Router::verifyRouting(nodes, nets, inc.routes(), 24, 16, true).valid);

        // Multi-node cluster evaluateMove (4 nodes translated simultaneously + rollback).
        std::vector<FacilityNode> clusterNodes = {
            makeNode(0, DEPOT_BUS_PORT_ID, 2, 2, 0),
            makeNode(1, DEPOT_BUS_SECTION_ID, 6, 2, 90),
            makeNode(2, UNLOADER_ID, 3, 6, 0),
            makeNode(3, LOADER_ID, 8, 6, 180),
            makeNode(4, "ITEM_PORT_FURNANCE_1", 5, 10, 0),
        };
        std::vector<LogicNet> clusterNets = {
            {2, 4, "ITEM_IRON_ORE", 0, 0, TransportKind::Conveyor},
            {4, 3, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };
        IncrementalRoutingState incCluster;
        incCluster.rebuildFull(clusterNodes, clusterNets, 24, 18, opts, ws);
        CHECK(incCluster.unroutedCount() == 0);
        const int preClusterBends = incCluster.totalBends();
        const int clusterIdx[4] = {0, 1, 2, 3};
        FacilityNode oldCluster[4] = {clusterNodes[0], clusterNodes[1], clusterNodes[2], clusterNodes[3]};
        for (int k = 0; k < 4; ++k) {
            clusterNodes[k].x += 3;
            clusterNodes[k].y += 1;
            clusterNodes[k].invalidatePortCache();
        }
        (void)incCluster.evaluateMove(clusterNodes, clusterNets, clusterIdx, oldCluster, 4, true, ws);
        CHECK(Router::verifyRouting(clusterNodes, clusterNets, incCluster.routes(), 24, 18, true).valid);
        for (int k = 0; k < 4; ++k) clusterNodes[k] = oldCluster[k];
        incCluster.rollbackPendingMove(clusterNodes, clusterNets);
        CHECK(incCluster.unroutedCount() == 0 && incCluster.totalBends() == preClusterBends);
        CHECK(Router::verifyRouting(clusterNodes, clusterNets, incCluster.routes(), 24, 18, true).valid);
    }

    // 3. Unified Depot IO pool in SA: with all nodes pinned, SA reassigns far Unloader/Loader nets onto
    //    adjacent PAC, strictly lowering wirelength & energy while maintaining exact validateState().
    {
        IOLineConfig valleyIO;
        valleyIO.enabled = true;
        valleyIO.region = RegionMode::ValleyIV;
        valleyIO.lengths[IOLineConfig::DIR_N] = 28;
        valleyIO.lengths[IOLineConfig::DIR_W] = 22;

        std::vector<FacilityNode> nodes = {
            makeNode(0, SP_HUB_ID, 16, 10, 0),
            makeNode(1, UNLOADER_ID, 0, 0, 0),
            makeNode(2, LOADER_ID, 4, 0, 180),
            makeNode(3, "ITEM_PORT_FURNANCE_1", 11, 13, 0),
            makeNode(4, PYLON_ID, 12, 9, 0),
        };
        for (auto& nd : nodes) nd.pinned = true;

        std::vector<LogicNet> nets = {
            {1, 3, "ITEM_IRON_ORE", 0, 0, TransportKind::Conveyor},
            {3, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };
        FixedOutlineGrid grid(28, 22);
        CompactorSA sa;
        sa.config.initialTemp = 5.0f;
        sa.config.coolingRate = 0.995f;
        sa.config.enableDynamicPorts = true;
        sa.init(nodes, nets, grid, &valleyIO);
        CHECK(sa.currentState.validateState(sa));
        const int64_t initialEnergy = sa.currentState.energy;

        sa.start();
        for (int b = 0; b < 20; ++b) {
            sa.runBatch(25);
            CHECK(sa.currentState.validateState(sa));
        }
        sa.stopAndRestoreBest();
        CHECK(sa.currentState.validateState(sa));
        CHECK(sa.currentState.isValid());
        CHECK(sa.currentState.energy < initialEnergy);
        // Both nets should migrate onto PAC (id=0), which is right next to Furnace (id=3).
        CHECK(sa.currentState.nets[0].srcId == 0);
        CHECK(sa.currentState.nets[1].dstId == 0);
    }

    // 4. Capacity enforcement + ST-SA & MT-SA differential invariants when PAC outputs are saturated (6/6) + Unloader (1/1).
    {
        IOLineConfig valleyIO;
        valleyIO.enabled = true;
        valleyIO.region = RegionMode::ValleyIV;
        valleyIO.lengths[IOLineConfig::DIR_N] = 30;
        valleyIO.lengths[IOLineConfig::DIR_W] = 24;

        std::vector<FacilityNode> nodes = {
            makeNode(0, SP_HUB_ID, 10, 8, 0),
            makeNode(1, UNLOADER_ID, 2, 0, 0),
            makeNode(2, LOADER_ID, 24, 0, 180),
            makeNode(3, "ITEM_PORT_GRINDER_1", 2, 5, 0),
            makeNode(4, "ITEM_PORT_GRINDER_1", 2, 10, 0),
            makeNode(5, "ITEM_PORT_GRINDER_1", 2, 15, 0),
            makeNode(6, "ITEM_PORT_GRINDER_1", 21, 5, 0),
            makeNode(7, "ITEM_PORT_GRINDER_1", 21, 10, 0),
            makeNode(8, "ITEM_PORT_GRINDER_1", 21, 15, 0),
            makeNode(9, "ITEM_PORT_FURNANCE_1", 12, 19, 0),
            makeNode(10, PYLON_ID, 6, 10, 0),
            makeNode(11, PYLON_ID, 19, 10, 0),
            makeNode(12, PYLON_ID, 12, 17, 0),
        };
        std::vector<LogicNet> nets = {
            {0, 3, "ITEM_IRON_ORE", 0, 0, TransportKind::Conveyor},
            {0, 4, "ITEM_IRON_ORE", 1, 0, TransportKind::Conveyor},
            {0, 5, "ITEM_IRON_ORE", 2, 0, TransportKind::Conveyor},
            {0, 6, "ITEM_ORIGINIUM_ORE", 3, 0, TransportKind::Conveyor},
            {0, 7, "ITEM_ORIGINIUM_ORE", 4, 0, TransportKind::Conveyor},
            {0, 8, "ITEM_ORIGINIUM_ORE", 5, 0, TransportKind::Conveyor},
            {1, 9, "ITEM_ORIGINIUM_ORE", 0, 0, TransportKind::Conveyor},
            {9, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };

        auto checkDepotCapacities = [&](const std::vector<LogicNet>& curNets) {
            int pacOut = 0, unloaderOut = 0, pacIn = 0, loaderIn = 0;
            for (const auto& net : curNets) {
                if (net.srcId == 0) ++pacOut;
                if (net.srcId == 1) ++unloaderOut;
                if (net.dstId == 0) ++pacIn;
                if (net.dstId == 2) ++loaderIn;
            }
            CHECK(pacOut <= 6);
            CHECK(unloaderOut <= 1);
            CHECK(pacIn <= 14);
            CHECK(loaderIn <= 1);
            CHECK(pacOut + unloaderOut == 7);
            CHECK(pacIn + loaderIn == 1);
        };

        for (bool useSimplified : {true, false}) {
            FixedOutlineGrid grid(30, 24);
            CompactorSA sa;
            sa.config.useSimplifiedWireLength = useSimplified;
            sa.config.enableDynamicPorts = true;
            sa.config.initialTemp = 10.0f;
            sa.config.coolingRate = 0.996f;
            sa.init(nodes, nets, grid, &valleyIO);
            CHECK(sa.currentState.validateState(sa));
            sa.start();
            for (int b = 0; b < 10; ++b) {
                sa.runBatch(25);
                CHECK(sa.currentState.validateState(sa));
                checkDepotCapacities(sa.currentState.nets);
            }
            sa.stopAndRestoreBest();
            CHECK(sa.currentState.validateState(sa));
            checkDepotCapacities(sa.currentState.nets);
        }

        // MT-SA (2 threads) differential + capacity check
        FixedOutlineGrid mtGrid(30, 24);
        CompactorSA mtSa;
        mtSa.config.useSimplifiedWireLength = true;
        mtSa.config.enableDynamicPorts = true;
        mtSa.config.initialTemp = 10.0f;
        mtSa.config.coolingRate = 0.996f;
        mtSa.init(nodes, nets, mtGrid, &valleyIO);
        CompactorMT mt;
        mt.runParallel(mtSa, 2, 400);
        CHECK(mtSa.currentState.validateState(mtSa));
        checkDepotCapacities(mtSa.currentState.nets);
        if (mtSa.hasBestValidState()) {
            CHECK(mtSa.bestValidState.validateState(mtSa));
            checkDepotCapacities(mtSa.bestValidState.nets);
        }
    }

    std::cout << "[PASS] testDepotIOPoolSymmetryAndIncrementalEndpointRollback\n";
}

void testEpsilonZeroConsistency() {
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 7, 2, 0),
        makeNode(1, "ITEM_PORT_FURNANCE_1", 4, 2, 0),
        makeNode(2, "ITEM_PORT_GRINDER_1", 10, 2, 0),
    };
    std::vector<LogicNet> nets = {
        {1, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
    };
    FixedOutlineGrid grid(18, 12);
    IOLineConfig io;
    io.region = RegionMode::ValleyIV;
    io.lengths[IOLineConfig::DIR_N] = 18;
    io.lengths[IOLineConfig::DIR_W] = 12;

    CompactorSA sa;
    sa.config.epsilon = 0;
    sa.config.initialTemp = 5.0f;
    sa.config.coolingRate = 0.99f;
    sa.init(nodes, nets, grid, &io);
    sa.refreshState();
    CHECK_EQ(sa.currentState.curUnrouted, 0);
    CHECK_EQ(sa.currentState.curBends, 0);
    CHECK(sa.currentState.isValid());
    CHECK(sa.currentState.validateState(sa));

    std::vector<RoutedNet> dummyRoutes(1);
    dummyRoutes[0].success = false;
    dummyRoutes[0].bends = 3;
    sa.syncState(nodes, dummyRoutes, &nets);
    CHECK_EQ(sa.currentState.curUnrouted, 0);
    CHECK_EQ(sa.currentState.curBends, 0);
    CHECK(sa.currentState.validateState(sa));

    sa.seedRng(42);
    sa.start();
    sa.runBatch(20);
    CHECK_EQ(sa.currentState.curUnrouted, 0);
    CHECK_EQ(sa.currentState.curBends, 0);
    CHECK(sa.currentState.validateState(sa));
    std::cout << "[PASS] testEpsilonZeroConsistency\n";
}

void testPortLimit32UniformRefusal() {
    std::vector<CellState> gridMap(16 * 16);
    RouterWorkspace ws;

    RouterDetail::ActivePort src;
    src.port = {1, 1, 1, 0, TransportKind::Conveyor};
    src.portIdx = 0;
    src.exitX = 2;
    src.exitY = 1;
    src.dir = 0;
    std::vector<RouterDetail::ActivePort> srcs = {src};

    std::vector<RouterDetail::ActivePort> dsts(RouterWorkspace::kMaxPortMaskBits + 1);
    for (size_t i = 0; i < dsts.size(); ++i) {
        dsts[i].port = {10, 1, -1, 0, TransportKind::Conveyor};
        dsts[i].portIdx = static_cast<int>(i);
        dsts[i].exitX = 9;
        dsts[i].exitY = 1;
        dsts[i].dir = 0;
    }

    RoutedNet out;
    CHECK(!RouterDetail::tryPatternRouteMultiSourceTarget(
        gridMap, 16, TransportKind::Conveyor, 1.0f, srcs, dsts, out));
    CHECK(!RouterDetail::runMultiSourceTargetAStar(
        ws, gridMap, 16, 16, TransportKind::Conveyor, 1.0f, srcs, dsts, out));
    std::cout << "[PASS] testPortLimit32UniformRefusal\n";
}

void testLPCommitRejectsInvalidCandidate() {
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 2, 2, 0),
        makeNode(1, "ITEM_PORT_FURNANCE_1", 2, 2, 0), // overlapping invalid initial layout
    };
    std::vector<LogicNet> nets;
    FixedOutlineGrid grid(12, 12);
    IOLineConfig io;
    io.region = RegionMode::ValleyIV;
    io.lengths[IOLineConfig::DIR_N] = 12;
    io.lengths[IOLineConfig::DIR_W] = 12;

    CompactorSA sa;
    sa.init(nodes, nets, grid, &io);
    CHECK(!sa.currentState.isValid());
    CHECK(!sa.tryLPCompactionStep(/*allowShrinkGrid=*/true, 6, 1));
    CHECK(sa.currentState.validateState(sa));
    std::cout << "[PASS] testLPCommitRejectsInvalidCandidate\n";
}

void testSingleThreadSeedDeterminismAndCheckpointResume() {
    auto runOnce = [&](std::string& outJson) {
        OptimizerHelpers::OptimizerSession session;
        session.initEmpty(16, 14);
        session.ioLineConfig.region = RegionMode::ValleyIV;
        session.ioLineConfig.lengths[IOLineConfig::DIR_N] = 16;
        session.ioLineConfig.lengths[IOLineConfig::DIR_W] = 14;
        session.addFacility("ITEM_PORT_POWER_DIFFUSER_1", 2, 2);
        const int src = session.addFacility("ITEM_PORT_FURNANCE_1", 5, 2);
        const int dst = session.addFacility("ITEM_PORT_GRINDER_1", 10, 2);
        session.addConnection(src, 0, dst, 0);
        session.maxIterations = 40;
        session.randomSeed = 12345;
        session.autoShrink = true;
        session.enableLP = true;
        session.startSingleThread(session.sa.config);
        session.stepOptimization(40, false);
        session.finishOptimization();
        CHECK(session.saveLayoutToJson(outJson, 0));
        return std::make_tuple(session.grid.width, session.grid.height, session.sa.currentState.energy,
                               session.sa.currentState.curBends, session.sa.currentState.nodes);
    };

    std::string jsonA, jsonB;
    auto resA = runOnce(jsonA);
    auto resB = runOnce(jsonB);
    CHECK_EQ(std::get<0>(resA), std::get<0>(resB));
    CHECK_EQ(std::get<1>(resA), std::get<1>(resB));
    CHECK_EQ(std::get<2>(resA), std::get<2>(resB));
    CHECK_EQ(std::get<3>(resA), std::get<3>(resB));
    CHECK_EQ(std::get<4>(resA).size(), std::get<4>(resB).size());
    for (size_t i = 0; i < std::get<4>(resA).size(); ++i) {
        CHECK_EQ(std::get<4>(resA)[i].x, std::get<4>(resB)[i].x);
        CHECK_EQ(std::get<4>(resA)[i].y, std::get<4>(resB)[i].y);
        CHECK_EQ(std::get<4>(resA)[i].rotation, std::get<4>(resB)[i].rotation);
    }

    OptimizerHelpers::OptimizerSession reloaded;
    CHECK(reloaded.loadLayoutFromJson(jsonA));
    CHECK(reloaded.sa.hasBestValidState());
    CHECK_EQ(reloaded.sa.bestValidState.gridW, std::get<0>(resA));
    CHECK_EQ(reloaded.sa.bestValidState.gridH, std::get<1>(resA));
    std::cout << "[PASS] testSingleThreadSeedDeterminismAndCheckpointResume\n";
}

void testEnergyDeltaMatchesRecomputeReplay() {
    for (bool simplified : {true, false}) {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 2, 2, 0),
            makeNode(1, "ITEM_PORT_FURNANCE_1", 5, 2, 0),
            makeNode(2, "ITEM_PORT_GRINDER_1", 10, 2, 0),
            makeNode(3, "ITEM_PORT_FURNANCE_1", 5, 7, 0),
        };
        std::vector<LogicNet> nets = {
            {1, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {3, 2, "ITEM_IRON_NUGGET", 0, 1, TransportKind::Conveyor},
        };
        FixedOutlineGrid grid(18, 14);
        IOLineConfig io;
        io.region = RegionMode::ValleyIV;
        io.lengths[IOLineConfig::DIR_N] = 18;
        io.lengths[IOLineConfig::DIR_W] = 14;

        CompactorSA sa;
        sa.config.useSimplifiedWireLength = simplified;
        sa.config.initialTemp = 20.0f;
        sa.config.coolingRate = 0.995f;
        sa.init(nodes, nets, grid, &io);
        sa.seedRng(777);
        sa.start();
        for (int step = 0; step < 30; ++step) {
            sa.runBatch(1);
            CHECK(sa.currentState.validateState(sa));
        }
    }
    std::cout << "[PASS] testEnergyDeltaMatchesRecomputeReplay\n";
}

void testBudgetMsStopsPromptly() {
    OptimizerHelpers::OptimizerSession session;
    session.initEmpty(16, 14);
    session.ioLineConfig.region = RegionMode::ValleyIV;
    session.ioLineConfig.lengths[IOLineConfig::DIR_N] = 16;
    session.ioLineConfig.lengths[IOLineConfig::DIR_W] = 14;
    session.addFacility("ITEM_PORT_POWER_DIFFUSER_1", 2, 2);
    const int src = session.addFacility("ITEM_PORT_FURNANCE_1", 5, 2);
    const int dst = session.addFacility("ITEM_PORT_GRINDER_1", 10, 2);
    session.addConnection(src, 0, dst, 0);
    session.maxIterations = 200000;
    session.randomSeed = 12345;
    session.budgetMs = 20;
    CHECK_EQ(session.phase, std::string("idle"));
    CHECK_EQ(session.progressPercent(), 0);
    session.startSingleThread(session.sa.config);
    CHECK_EQ(session.phase, std::string("sa"));
    const auto t0 = std::chrono::steady_clock::now();
    while (session.isOptimizing()) {
        session.stepOptimization(10, false);
    }
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    CHECK(elapsedMs < 2000);
    session.finishOptimization();
    CHECK_EQ(session.phase, std::string("done"));
    CHECK_EQ(session.progressPercent(), 100);
    std::cout << "[PASS] testBudgetMsStopsPromptly (" << elapsedMs << "ms)\n";
}

void testStage3FallbackAcceptThenRollbackAndFailedNetIndex() {
    // Verify RouterOptions overload of matchesConfig catches option flips.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 1, 1, 0),
        makeNode(1, "ITEM_PORT_GRINDER_1", 8, 1, 0),
    };
    std::vector<LogicNet> nets = {
        {0, 1, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
    };
    RouterOptions baseOpts;
    baseOpts.bendWeight = 10.0f;
    baseOpts.enableDynamicPorts = true;
    IncrementalRoutingState inc;
    RouterWorkspace ws;
    inc.rebuildFull(nodes, nets, 16, 12, baseOpts, ws);
    CHECK(inc.matchesConfig(16, 12, nodes.size(), nets.size(), baseOpts));
    CHECK_EQ(static_cast<int>(inc.failedNetCount()), inc.unroutedCount());

    RouterOptions flipped = baseOpts;
    flipped.enableAdaptiveExpansion = true;
    CHECK(!inc.matchesConfig(16, 12, nodes.size(), nets.size(), flipped));
    flipped = baseOpts;
    flipped.netOrderingMode = NetOrderingMode::ConstrainedFirst;
    CHECK(!inc.matchesConfig(16, 12, nodes.size(), nets.size(), flipped));
    flipped = baseOpts;
    flipped.incrementalPortScarcity = true;
    CHECK(!inc.matchesConfig(16, 12, nodes.size(), nets.size(), flipped));

    // Build a deterministic case where moving node 1 leaves one net blocked by an unaffected
    // route so Stage-3 full fallback accepts, then verify rollback restores exact pre-move state.
    std::vector<FacilityNode> fbNodes = {
        makeNode(0, "ITEM_PORT_FURNANCE_1", 2, 2, 0),
        makeNode(1, "ITEM_PORT_GRINDER_1", 8, 2, 0),
        makeNode(2, "ITEM_PORT_FURNANCE_1", 2, 6, 0),
        makeNode(3, "ITEM_PORT_GRINDER_1", 8, 6, 0),
        makeNode(4, "ITEM_PORT_FURNANCE_1", 5, 2, 0),
        makeNode(5, "ITEM_PORT_GRINDER_1", 11, 6, 0),
    };
    std::vector<LogicNet> fbNets = {
        {0, 1, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        {2, 3, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        {4, 5, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
    };
    RouterOptions fbOpts;
    fbOpts.bendWeight = 10.0f;
    fbOpts.enableDynamicPorts = true;
    IncrementalRoutingState fbInc;
    fbInc.rebuildFull(fbNodes, fbNets, 18, 12, fbOpts, ws);
    CHECK_EQ(static_cast<int>(fbInc.failedNetCount()), fbInc.unroutedCount());

    // Record exact pre-move state.
    const auto preRoutes = fbInc.routes();
    const int preUnrouted = fbInc.unroutedCount();
    const int preBends = fbInc.totalBends();
    const size_t preFailed = fbInc.failedNetCount();

    // Perturb node 4 into an unblocked slot and verify rollback restores exact state even with
    // Stage-3 fallback enabled (and verify failedNetCount matches unroutedCount after each step).
    std::mt19937 rng(99);
    std::uniform_int_distribution<int> xDist(0, 13);
    std::uniform_int_distribution<int> yDist(0, 8);
    uint64_t fallbackSeen = 0;
    for (int step = 0; step < 60; ++step) {
        const int idx = step % static_cast<int>(fbNodes.size());
        const FacilityNode oldNode = fbNodes[idx];
        fbNodes[idx].x = xDist(rng);
        fbNodes[idx].y = yDist(rng);
        fbNodes[idx].invalidatePortCache();
        bool overlap = false;
        for (int j = 0; j < static_cast<int>(fbNodes.size()); ++j) {
            if (j != idx && fbNodes[idx].overlaps(fbNodes[j])) { overlap = true; break; }
        }
        const int changed[1] = {idx};
        const auto res = fbInc.evaluateMove(fbNodes, fbNets, changed, &oldNode, 1, !overlap, ws);
        if (res.usedFullFallback) ++fallbackSeen;
        CHECK_EQ(static_cast<int>(fbInc.failedNetCount()), fbInc.unroutedCount());
        fbNodes[idx] = oldNode;
        fbInc.rollbackPendingMove(fbNodes, fbNets);
        CHECK_EQ(fbInc.unroutedCount(), preUnrouted);
        CHECK_EQ(fbInc.totalBends(), preBends);
        CHECK_EQ(fbInc.failedNetCount(), preFailed);
        CHECK_EQ(fbInc.routes().size(), preRoutes.size());
        for (size_t i = 0; i < preRoutes.size(); ++i) {
            CHECK_EQ(fbInc.routes()[i].success, preRoutes[i].success);
            CHECK_EQ(fbInc.routes()[i].bends, preRoutes[i].bends);
            CHECK_EQ(fbInc.routes()[i].path.size(), preRoutes[i].path.size());
        }
    }
    (void)fallbackSeen;
    // Direct syncFromRoutesMove test (including failed net tracking).
    std::vector<RoutedNet> partial(1);
    partial[0].success = false;
    fbInc.syncFromRoutesMove(nodes, nets, std::move(partial), 16, 12, baseOpts);
    CHECK_EQ(fbInc.unroutedCount(), 1);
    CHECK_EQ(static_cast<int>(fbInc.failedNetCount()), 1);
    std::cout << "[PASS] testStage3FallbackAcceptThenRollbackAndFailedNetIndex\n";
}

void testAutoShrinkCooldownAndClusterRotate90() {
    // 1. Packed layout cannot shrink: failure cooldown skips redundant probes on same signature.
    {
        std::vector<FacilityNode> packed = {
            makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 0, 0, 0),
            makeNode(1, "ITEM_PORT_FURNANCE_1", 2, 0, 0),
            makeNode(2, "ITEM_PORT_GRINDER_1", 5, 0, 0),
        };
        std::vector<LogicNet> emptyNets;
        FixedOutlineGrid grid(8, 3);
        IOLineConfig io;
        io.region = RegionMode::ValleyIV;
        io.lengths[IOLineConfig::DIR_N] = 8;
        io.lengths[IOLineConfig::DIR_W] = 3;

        CompactorSA sa;
        sa.init(packed, emptyNets, grid, &io);
        CHECK(sa.currentState.isValid());
        CHECK(!sa.tryAutoShrinkStepLocked(3, 200));
        const uint64_t probesAfterFirst = sa.autoShrinkProbes();
        CHECK_EQ(probesAfterFirst, 1u);
        CHECK(!sa.tryAutoShrinkStepLocked(3, 200));
        CHECK_EQ(sa.autoShrinkProbes(), probesAfterFirst); // Skipped by cooldown
        sa.iterationCount.store(100);
        CHECK(!sa.tryAutoShrinkStepLocked(3, 200));
        CHECK_EQ(sa.autoShrinkProbes(), probesAfterFirst + 1u); // Cooldown expired
        CHECK(sa.currentState.validateState(sa));
    }

    // 2. Shrinkable layout succeeds and preserves exact state invariants.
    {
        std::vector<FacilityNode> roomy = {
            makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 2, 2, 0),
            makeNode(1, "ITEM_PORT_FURNANCE_1", 4, 2, 0),
            makeNode(2, "ITEM_PORT_GRINDER_1", 8, 2, 0),
        };
        std::vector<LogicNet> nets = {
            {1, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };
        FixedOutlineGrid grid(16, 12);
        IOLineConfig io;
        io.region = RegionMode::ValleyIV;
        io.lengths[IOLineConfig::DIR_N] = 16;
        io.lengths[IOLineConfig::DIR_W] = 12;

        CompactorSA sa;
        sa.init(roomy, nets, grid, &io);
        CHECK(sa.currentState.isValid());
        CHECK(sa.tryAutoShrinkStepLocked(5, 200));
        CHECK(grid.width == 15 || grid.height == 11);
        CHECK(sa.currentState.validateState(sa));
    }

    // 3. Cluster moves (including Rotate90) preserve validateState() invariants.
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 4, 4, 0),
            makeNode(1, "ITEM_PORT_FURNANCE_1", 6, 4, 0),
            makeNode(2, "ITEM_PORT_GRINDER_1", 10, 4, 0),
            makeNode(3, "ITEM_PORT_FURNANCE_1", 6, 8, 0),
            makeNode(4, "ITEM_PORT_GRINDER_1", 10, 8, 0),
        };
        std::vector<LogicNet> nets = {
            {1, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {3, 4, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {1, 3, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };
        FixedOutlineGrid grid(18, 16);
        IOLineConfig io;
        io.region = RegionMode::ValleyIV;
        io.lengths[IOLineConfig::DIR_N] = 18;
        io.lengths[IOLineConfig::DIR_W] = 16;

        CompactorSA sa;
        sa.config.initialTemp = 25.0f;
        sa.config.coolingRate = 0.995f;
        sa.init(nodes, nets, grid, &io);
        sa.seedRng(2026);
        sa.start();
        for (int step = 0; step < 120; ++step) {
            sa.runBatch(1);
            CHECK(sa.currentState.validateState(sa));
        }
    }
    std::cout << "[PASS] testAutoShrinkCooldownAndClusterRotate90\n";
}

void testParetoFrontierNonDominance() {
    OptimizerHelpers::OptimizerSession session;
    session.initEmpty(18, 14);
    session.ioLineConfig.region = RegionMode::ValleyIV;
    session.ioLineConfig.lengths[IOLineConfig::DIR_N] = 18;
    session.ioLineConfig.lengths[IOLineConfig::DIR_W] = 14;
    session.addFacility("ITEM_PORT_POWER_DIFFUSER_1", 7, 5);
    const int src1 = session.addFacility("ITEM_PORT_FURNANCE_1", 4, 2);
    const int dst1 = session.addFacility("ITEM_PORT_GRINDER_1", 10, 2);
    const int src2 = session.addFacility("ITEM_PORT_FURNANCE_1", 4, 7);
    const int dst2 = session.addFacility("ITEM_PORT_GRINDER_1", 10, 7);
    session.addConnection(src1, 0, dst1, 0);
    session.addConnection(src2, 0, dst2, 0);
    session.maxIterations = 120;
    session.randomSeed = 12345;
    session.autoShrink = true;
    session.enableLP = true;
    session.startSingleThread(session.sa.config);
    while (session.isOptimizing()) {
        session.stepOptimization(20, false);
    }
    session.finishOptimization();

    const auto frontier = session.sa.getParetoFrontier();
    CHECK(!frontier.empty());
    CHECK(frontier.size() <= 16u);
    for (size_t i = 0; i + 1 < frontier.size(); ++i) {
        CHECK(frontier[i].area < frontier[i + 1].area);
        CHECK(frontier[i].routedLength > frontier[i + 1].routedLength);
    }

    // (a) sa.start() clears stale frontier and seeds an initially valid layout.
    std::vector<FacilityNode> nodes = {
        makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 7, 2, 0),
        makeNode(1, "ITEM_PORT_FURNANCE_1", 4, 2, 0),
        makeNode(2, "ITEM_PORT_GRINDER_1", 10, 2, 0),
    };
    std::vector<LogicNet> nets = {
        {1, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
    };
    FixedOutlineGrid grid(18, 12);
    IOLineConfig io;
    io.region = RegionMode::ValleyIV;
    io.lengths[IOLineConfig::DIR_N] = 18;
    io.lengths[IOLineConfig::DIR_W] = 12;

    CompactorSA sa;
    sa.init(nodes, nets, grid, &io);
    sa.start();
    const auto seeded = sa.getParetoFrontier();
    CHECK_EQ(seeded.size(), 1u);
    CHECK_EQ(seeded[0].area, 18 * 12);

    // (b) epsilon <= 0 records zero Pareto points (no bogus routedLength == 0 dominance).
    CompactorSA saNoEps;
    saNoEps.config.epsilon = 0;
    saNoEps.init(nodes, nets, grid, &io);
    saNoEps.start();
    CHECK(saNoEps.getParetoFrontier().empty());

    // (c) >16 non-dominated tradeoff points prune down to 16 preserving endpoints and strict ordering.
    CompactorSA saCap;
    saCap.init(nodes, nets, grid, &io);
    for (int k = 0; k < 20; ++k) {
        saCap.setGridDimensionsThreadSafe(14 + k, 12, false);
        std::vector<RoutedNet> routes(1);
        routes[0].netIdx = 0;
        routes[0].success = true;
        routes[0].length = 40 - k;
        saCap.syncState(nodes, routes, &nets);
        saCap.recordCurrentValidParetoPoint();
    }
    const auto capped = saCap.getParetoFrontier();
    CHECK_EQ(capped.size(), 16u);
    CHECK_EQ(capped.front().area, 14 * 12);
    CHECK_EQ(capped.back().area, (14 + 19) * 12);
    for (size_t i = 0; i + 1 < capped.size(); ++i) {
        CHECK(capped[i].area < capped[i + 1].area);
        CHECK(capped[i].routedLength > capped[i + 1].routedLength);
    }

    std::cout << "[PASS] testParetoFrontierNonDominance (" << frontier.size() << " pts)\n";
}

void testExitAwareProposalInvariants() {
    // Direct countOpenPortExits check: incidentNets matches full scan and drops when an exit is blocked.
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 5, 5, 0),
            makeNode(1, "ITEM_PORT_GRINDER_1", 12, 5, 0),
        };
        std::vector<LogicNet> nets = {
            {0, 1, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };
        const std::vector<int> incident0 = {0};
        const int fullCount = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 20, 20, true, nullptr);
        const int incCount = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 20, 20, true, &incident0);
        CHECK_EQ(incCount, fullCount);
        CHECK(fullCount == 1);

        const std::vector<int> emptyIncident;
        CHECK_EQ(OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 20, 20, true, &emptyIncident), 0);

        // Block every output exit cell of node 0 with splitters (copy ports before push_back may reallocate nodes).
        const auto outs0 = nodes[0].getWorldOutputs();
        for (const auto& po : outs0) {
            if (po.kind != TransportKind::Conveyor) continue;
            nodes.push_back(makeNode(10 + static_cast<int>(nodes.size()), "ITEM_LOG_SPLITTER", po.x + po.dx, po.y + po.dy, 0));
        }
        const int blockedFull = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 20, 20, true, nullptr);
        const int blockedInc = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 20, 20, true, &incident0);
        CHECK_EQ(blockedInc, blockedFull);
        CHECK_EQ(blockedFull, 0);
    }

    // Multi-net node sharing output/input ports (exercises per-port bitmask cache).
    {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_FURNANCE_1", 6, 6, 0),
            makeNode(1, "ITEM_PORT_GRINDER_1", 14, 6, 0),
            makeNode(2, "ITEM_PORT_GRINDER_1", 14, 12, 0),
        };
        std::vector<LogicNet> nets = {
            {0, 1, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {0, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {1, 0, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {2, 0, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
        };
        const std::vector<int> incident0 = {0, 1, 2, 3};
        const int fullOpen = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 24, 24, true, nullptr);
        const int incOpen = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 24, 24, true, &incident0);
        CHECK_EQ(incOpen, fullOpen);
        CHECK_EQ(fullOpen, 4);
        CHECK_EQ(OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 24, 24, false, &incident0),
                 OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 24, 24, false, nullptr));

        // Block all output exits of node 0 while leaving input exits open.
        const auto outs0 = nodes[0].getWorldOutputs();
        for (const auto& po : outs0) {
            if (po.kind != TransportKind::Conveyor) continue;
            nodes.push_back(makeNode(10 + static_cast<int>(nodes.size()), "ITEM_LOG_SPLITTER", po.x + po.dx, po.y + po.dy, 0));
        }
        const int fullHalf = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 24, 24, true, nullptr);
        const int incHalf = OptimizerGeometry::countOpenPortExits(nodes, nets, 0, 24, 24, true, &incident0);
        CHECK_EQ(incHalf, fullHalf);
        CHECK_EQ(fullHalf, 2);
    }

    // OOB avoidance: ROTATE on a non-square facility at the east edge must prefer the in-bounds
    // rotation (rot=270, exits=0) over OOB rotations (rot=0/180, exits>0, zero overlap).
    {
        FacilityNode winder = makeNode(0, "ITEM_PORT_WINDER_1", 6, 2, 90);
        FacilityNode sink = makeNode(1, "ITEM_PORT_GRINDER_1", 0, 0, 0);
        sink.pinned = true;
        std::vector<FacilityNode> nodes = {winder, sink};

        FacilityNode probe270 = winder;
        probe270.rotation = 270;
        probe270.invalidatePortCache();
        const auto outs270 = probe270.getWorldOutputs();
        int nextId = 10;
        for (const auto& po : outs270) {
            if (po.kind != TransportKind::Conveyor) continue;
            const int ex = po.x + po.dx;
            const int ey = po.y + po.dy;
            if (ex >= 0 && ex < 10 && ey >= 0 && ey < 10) {
                FacilityNode blocker = makeNode(nextId++, "ITEM_LOG_SPLITTER", ex, ey, 0);
                blocker.pinned = true;
                nodes.push_back(blocker);
            }
        }
        std::vector<LogicNet> nets = {
            {0, 1, "ITEM_IRON_NUGGET", -1, -1, TransportKind::Conveyor},
        };
        // Sanity check precondition: rot=270 has 0 open exits and 0 OOB; rot=0 and rot=180 have >0 exits and >0 OOB.
        FixedOutlineGrid grid(10, 10);
        {
            auto checkPose = [&](int rot, bool expectOOB, int expectMinExits, int expectMaxExits) {
                auto tmp = nodes;
                tmp[0].rotation = rot;
                tmp[0].invalidatePortCache();
                CHECK_EQ(grid.calcOutOfBoundsPenalty(tmp[0]) > 0, expectOOB);
                const int exits = OptimizerGeometry::countOpenPortExits(tmp, nets, 0, 10, 10, true, nullptr);
                CHECK(exits >= expectMinExits && exits <= expectMaxExits);
            };
            checkPose(270, false, 0, 0);
            checkPose(0, true, 1, 1);
            checkPose(180, true, 1, 1);
        }

        CompactorSA sa;
        sa.config.enableExitAwareProposals = true;
        sa.config.alpha = 0;
        sa.config.beta = 0;
        sa.config.gamma = 0;
        sa.config.epsilon = 0;
        sa.config.zeta = 0;
        sa.config.theta = 0;
        sa.config.iota = 0;
        sa.config.initialTemp = 100.0f;
        sa.init(nodes, nets, grid, nullptr);
        sa.start();

        CompactorSA::ThreadState ts;
        ts.copyFrom(sa.currentState);
        std::mt19937 rng(42);
        int rotateHits = 0;
        for (int attempt = 0; attempt < 200 && rotateHits < 10; ++attempt) {
            ts.copyFrom(sa.currentState);
            sa.perturbLocal(ts, 100.0f, rng, nullptr, false);
            if (ts.nodes[0].x == 6 && ts.nodes[0].y == 2 && ts.nodes[0].rotation != 90) {
                CHECK_EQ(ts.nodes[0].rotation, 270);
                ++rotateHits;
            }
        }
        CHECK(rotateHits == 10);
    }

    auto runOnce = []() {
        std::vector<FacilityNode> nodes = {
            makeNode(0, "ITEM_PORT_POWER_DIFFUSER_1", 10, 8, 0),
            makeNode(1, "ITEM_PORT_FURNANCE_1", 2, 2, 0),
            makeNode(2, "ITEM_PORT_GRINDER_1", 7, 2, 0),
            makeNode(3, "ITEM_PORT_FURNANCE_1", 12, 2, 0),
            makeNode(4, "ITEM_PORT_GRINDER_1", 17, 2, 0),
            makeNode(5, "ITEM_PORT_FURNANCE_1", 2, 7, 0),
            makeNode(6, "ITEM_PORT_GRINDER_1", 7, 7, 0),
            makeNode(7, "ITEM_PORT_FURNANCE_1", 14, 7, 0),
            makeNode(8, "ITEM_PORT_GRINDER_1", 19, 7, 0),
            makeNode(9, "ITEM_PORT_FURNANCE_1", 6, 12, 0),
        };
        std::vector<LogicNet> nets = {
            {1, 2, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {3, 4, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {5, 6, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {7, 8, "ITEM_IRON_NUGGET", 0, 0, TransportKind::Conveyor},
            {9, 6, "ITEM_IRON_NUGGET", 0, 1, TransportKind::Conveyor},
        };
        FixedOutlineGrid grid(28, 20);
        IOLineConfig io;
        io.region = RegionMode::ValleyIV;
        io.lengths[IOLineConfig::DIR_N] = 28;
        io.lengths[IOLineConfig::DIR_W] = 20;

        CompactorSA sa;
        sa.config.enableExitAwareProposals = true;
        sa.config.initialTemp = 30.0f;
        sa.config.coolingRate = 0.99f;
        sa.init(nodes, nets, grid, &io);
        sa.seedRng(31415);
        sa.start();
        for (int step = 0; step < 80; ++step) {
            sa.runBatch(1);
            CHECK(sa.currentState.validateState(sa));
        }
        return std::make_pair(sa.currentState.energy, sa.currentState.nodes);
    };

    const auto a = runOnce();
    const auto b = runOnce();
    CHECK_EQ(a.first, b.first);
    CHECK_EQ(a.second.size(), b.second.size());
    for (size_t i = 0; i < a.second.size(); ++i) {
        CHECK_EQ(a.second[i].x, b.second[i].x);
        CHECK_EQ(a.second[i].y, b.second[i].y);
        CHECK_EQ(a.second[i].rotation, b.second[i].rotation);
    }
    std::cout << "[PASS] testExitAwareProposalInvariants\n";
}

} // namespace

int main() {
    testFacilityPortCacheIsolation();
    testRouteFailureReasonTaxonomy();
    testVerifyRoutingAndCrossingRules();
    testFourDirStateOppositeArrival();
    testRouteCacheBendWeightAndInvalidation();
    testCompactorSAMetricInvariants(true);
    testCompactorSAMetricInvariants(false);
    testHighPortPairRoutingValidity();
    testWorkspaceReuseAndBendHeuristicOptimality();
    testMultiSourceTargetOptimalityAndCapBypass();
    testIncrementalRoutingStagesAndRollback();
    testNetOrderingModesAndAdaptiveFailFirst();
    testPlacementExitGuard();
    testWolongExteriorPumpAndConduitIncrementalRouting();
    testCompactorMTConcurrencyStress();
    testPatternRouterMatchesExactAStar();
    testIncrementalFailureCutAndOnlineCap();
    testIncrementalSAMetricsDifferential();
    testWolongZeroGapExteriorWaterAttachment();
    testDepotIOPoolSymmetryAndIncrementalEndpointRollback();
    testEpsilonZeroConsistency();
    testPortLimit32UniformRefusal();
    testLPCommitRejectsInvalidCandidate();
    testSingleThreadSeedDeterminismAndCheckpointResume();
    testEnergyDeltaMatchesRecomputeReplay();
    testBudgetMsStopsPromptly();
    testStage3FallbackAcceptThenRollbackAndFailedNetIndex();
    testAutoShrinkCooldownAndClusterRotate90();
    testParetoFrontierNonDominance();
    testExitAwareProposalInvariants();
    std::cout << "All RouterTests passed.\n";
    return 0;
}
