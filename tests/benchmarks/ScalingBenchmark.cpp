/**
 * @file ScalingBenchmark.cpp
 * @brief Placement-move routing telemetry harness (E1) for V≈100 fixtures.
 *
 * Loads a layout JSON, measures full routeAll and IncrementalRoutingState move
 * evaluation: affected nets, A* expansions, Stage-3 fallbacks, and failure
 * reason taxonomy. Diagnostic only; does not modify production behavior.
 *
 * Usage: endfield_scale_bench <layout.json> <gridW> <gridH> [moves] [seed] [order] [commitEvery] [guard] [adaptiveExp]
 *        order: shortest (default), constrained, adaptive, incscarcity
 *        commitEvery: commit 1 of N moves (default 10); 0 = rollback every move (valid state stays intact)
 *        guard: off (default) | reject (pre-filter candidate moves with placement exit guard)
 *        adaptiveExp: off (default) | on (enable opt-in Phase 1->2 adaptive A* expansion)
 */

#include "core/BlueprintParser.h"
#include "core/FacilityNode.h"
#include "core/GameData.h"
#include "core/LogicNet.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/Router.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr int kFailReasonCount = 7;

const char* failReasonName(RouteFailReason reason) {
    switch (reason) {
        case RouteFailReason::None: return "None";
        case RouteFailReason::Unknown: return "Unknown";
        case RouteFailReason::PortsInvalid: return "PortsInvalid";
        case RouteFailReason::ExitsBlocked: return "ExitsBlocked";
        case RouteFailReason::ExitsBlockedByPlacement: return "ExitsBlockedByPlacement";
        case RouteFailReason::MidGridBlocked: return "MidGridBlocked";
        case RouteFailReason::CappedByBudget: return "CappedByBudget";
    }
    return "Other";
}

void printHistogram(const char* label, const std::array<uint64_t, kFailReasonCount>& counts) {
    std::cout << "  " << label << ":";
    bool any = false;
    for (int i = 0; i < kFailReasonCount; ++i) {
        if (counts[static_cast<size_t>(i)] == 0) continue;
        any = true;
        std::cout << " " << failReasonName(static_cast<RouteFailReason>(i)) << "="
                  << counts[static_cast<size_t>(i)];
    }
    if (!any) std::cout << " none";
    std::cout << "\n";
}

std::array<uint64_t, kFailReasonCount> tallyRoutes(const std::vector<RoutedNet>& routes) {
    std::array<uint64_t, kFailReasonCount> counts{};
    for (const auto& r : routes) {
        if (r.success) continue;
        const int idx = static_cast<int>(r.failReason);
        if (idx >= 0 && idx < kFailReasonCount) counts[static_cast<size_t>(idx)]++;
        else counts[static_cast<size_t>(RouteFailReason::Unknown)]++;
    }
    return counts;
}

bool overlapsAnyOther(const std::vector<FacilityNode>& nodes, int idx) {
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        if (i != idx && nodes[idx].overlaps(nodes[static_cast<size_t>(i)])) return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "Usage: " << argv[0]
                  << " <layout.json> <gridW> <gridH> [moves=500] [seed=12345]"
                  << " [order=shortest|constrained|adaptive|incscarcity] [commitEvery=10]"
                  << " [guard=off|reject] [adaptiveExp=off|on]\n";
        return 2;
    }

    const std::string layoutPath = argv[1];
    const int gridW = std::atoi(argv[2]);
    const int gridH = std::atoi(argv[3]);
    const int moves = (argc >= 5) ? std::max(0, std::atoi(argv[4])) : 500;
    const uint32_t seed = (argc >= 6) ? static_cast<uint32_t>(std::strtoul(argv[5], nullptr, 10)) : 12345u;
    const std::string orderName = (argc >= 7) ? argv[6] : "shortest";
    const int commitEvery = (argc >= 8) ? std::max(0, std::atoi(argv[7])) : 10;
    const std::string guardMode = (argc >= 9) ? argv[8] : "off";
    const bool guardEnabled = (guardMode == "reject");
    const std::string adaptiveExpMode = (argc >= 10) ? argv[9] : "off";
    const bool adaptiveExpEnabled = (adaptiveExpMode == "on");

    if (GameData::instance().getFacilityTypes().empty()) {
        std::cerr << "ERROR: GameData not loaded (run from repository root)\n";
        return 1;
    }

    BlueprintParser::Layout layout;
    if (!BlueprintParser::loadLayout(layout, layoutPath)) {
        std::cerr << "ERROR: failed to load layout: " << layoutPath << "\n";
        return 1;
    }

    std::cout << "=== E1 Scaling / Failure-Taxonomy Telemetry ===\n";
    std::cout << "layout=" << layoutPath << " nodes=" << layout.nodes.size()
              << " nets=" << layout.nets.size() << " grid=" << gridW << "x" << gridH
              << " moves=" << moves << " seed=" << seed << " order=" << orderName
              << " commitEvery=" << commitEvery << " guard=" << guardMode
              << " adaptiveExp=" << adaptiveExpMode << "\n";

    RouterOptions opts;
    opts.bendWeight = 10.0f;
    opts.enableDynamicPorts = true;
    opts.portSearchMode = PortSearchMode::MultiSourceTarget;
    if (orderName == "constrained") opts.netOrderingMode = NetOrderingMode::ConstrainedFirst;
    else if (orderName == "adaptive") opts.netOrderingMode = NetOrderingMode::AdaptiveFailFirst;
    else if (orderName == "incscarcity") opts.incrementalPortScarcity = true;
    if (adaptiveExpEnabled) opts.enableAdaptiveExpansion = true;

    // 1. Full routeAll on the initial layout (also seeds RouteCache probe).
    RouterWorkspace ws;
    RouteCache probeCache;
    const auto fullStart = std::chrono::steady_clock::now();
    auto fullRoutes = Router::routeAll(layout.nodes, layout.nets, gridW, gridH, opts, &probeCache, &ws);
    const auto fullEnd = std::chrono::steady_clock::now();
    const double fullMs = std::chrono::duration<double, std::milli>(fullEnd - fullStart).count();
    const uint64_t fullExpansions = ws.lastExpandedNodes;
    int fullRouted = 0;
    for (const auto& r : fullRoutes) if (r.success) ++fullRouted;
    std::cout << "full_routeAll: " << std::fixed << std::setprecision(2) << fullMs
              << " ms | routed=" << fullRouted << "/" << layout.nets.size()
              << " | expansions=" << fullExpansions << "\n";
    printHistogram("initial_fail_reasons", tallyRoutes(fullRoutes));

    // 2. Incremental move evaluation on random placement perturbations.
    IncrementalRoutingState inc;
    RouterWorkspace incWs;
    inc.rebuildFull(layout.nodes, layout.nets, gridW, gridH, opts, incWs);
    incWs.lastExpandedNodes = 0;

    std::vector<int> movable;
    movable.reserve(layout.nodes.size());
    for (int i = 0; i < static_cast<int>(layout.nodes.size()); ++i) {
        if (!layout.nodes[static_cast<size_t>(i)].pinned) movable.push_back(i);
    }
    if (movable.empty()) movable.push_back(0);

    std::vector<FacilityNode> nodes = layout.nodes;
    const auto& nets = layout.nets;
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> nodeDist(0, static_cast<int>(movable.size()) - 1);
    std::uniform_int_distribution<int> deltaDist(-2, 2);

    uint64_t interactions = 0;
    uint64_t accepted = 0;
    uint64_t affectedTotal = 0;
    uint64_t expansionsTotal = 0;
    uint64_t unroutedSum = 0;
    uint64_t fallbackSteps = 0;
    uint64_t overlapSteps = 0;
    uint64_t guardRejected = 0;
    std::array<uint64_t, kFailReasonCount> stepFailNonOverlap{};
    std::array<uint64_t, kFailReasonCount> stepFailOverlap{};
    std::array<uint64_t, kFailReasonCount> newFailNonOverlap{};
    std::array<uint64_t, kFailReasonCount> newFailOverlap{};
    std::vector<uint8_t> wasSuccess(nets.size(), 0);

    const auto moveStart = std::chrono::steady_clock::now();
    for (int step = 0; step < moves; ++step) {
        for (size_t i = 0; i < inc.routes().size(); ++i) {
            wasSuccess[i] = inc.routes()[i].success ? 1u : 0u;
        }
        const int idx = movable[static_cast<size_t>(nodeDist(rng))];
        const FacilityNode oldNode = nodes[static_cast<size_t>(idx)];
        FacilityNode& cur = nodes[static_cast<size_t>(idx)];
        cur.x = std::clamp(cur.x + deltaDist(rng), 0, std::max(0, gridW - cur.getW()));
        cur.y = std::clamp(cur.y + deltaDist(rng), 0, std::max(0, gridH - cur.getH()));
        cur.invalidatePortCache();

        const bool overlap = overlapsAnyOther(nodes, idx);
        if (overlap) ++overlapSteps;
        if (guardEnabled && !overlap) {
            const int changed[1] = {idx};
            if (OptimizerGeometry::placementExitGuardRejects(
                    nodes, nets, changed, &oldNode, 1, gridW, gridH,
                    opts.enableDynamicPorts)) {
                ++guardRejected;
                nodes[static_cast<size_t>(idx)] = oldNode;
                continue;
            }
        }
        const bool allowOnlineCap = overlap; // SA allows fallback when overlap==0/OOB==0
        const bool allowFallback = !overlap;

        const int changed[1] = {idx};
        const uint64_t expBefore = incWs.lastExpandedNodes;
        const auto res = inc.evaluateMove(nodes, nets, changed, &oldNode, 1, allowFallback,
                                          incWs, std::numeric_limits<int64_t>::max(), 0, 0,
                                          allowOnlineCap);
        const uint64_t expAfter = incWs.lastExpandedNodes;
        expansionsTotal += (expAfter >= expBefore) ? (expAfter - expBefore) : expAfter;
        interactions++;
        affectedTotal += static_cast<uint64_t>(res.affectedNetCount);
        unroutedSum += static_cast<uint64_t>(res.unrouted);
        if (res.usedFullFallback) fallbackSteps++;

        auto& failHist = overlap ? stepFailOverlap : stepFailNonOverlap;
        auto& newFailHist = overlap ? newFailOverlap : newFailNonOverlap;
        for (size_t i = 0; i < inc.routes().size(); ++i) {
            const auto& r = inc.routes()[i];
            if (r.success) continue;
            const int ri = static_cast<int>(r.failReason);
            const size_t hIdx = (ri >= 0 && ri < kFailReasonCount)
                ? static_cast<size_t>(ri) : static_cast<size_t>(RouteFailReason::Unknown);
            failHist[hIdx]++;
            if (wasSuccess[i]) newFailHist[hIdx]++;
        }

        const bool accept = (commitEvery > 0 && (step % commitEvery == 0));
        if (accept) {
            ++accepted;
            inc.commitPendingMove();
        } else {
            nodes[static_cast<size_t>(idx)] = oldNode;
            inc.rollbackPendingMove(nodes, nets);
        }
    }
    const auto moveEnd = std::chrono::steady_clock::now();
    const double moveMs = std::chrono::duration<double, std::milli>(moveEnd - moveStart).count();
    const double movesPerSec = (moveMs > 0.0) ? (static_cast<double>(moves) * 1000.0 / moveMs) : 0.0;

    std::cout << "\nincremental_moves: " << std::fixed << std::setprecision(2) << moveMs
              << " ms | moves/s=" << movesPerSec
              << " | accepted=" << accepted << "/" << moves
              << " | avg_affected=" << (moves > 0 ? static_cast<double>(affectedTotal) / moves : 0.0)
              << "/" << nets.size()
              << " | avg_expansions=" << (moves > 0 ? static_cast<double>(expansionsTotal) / moves : 0.0)
              << " | guard_rejected=" << guardRejected << "\n";
    std::cout << "  full_fallbacks=" << inc.totalFullFallbacks()
              << " (attempts=" << inc.totalFullFallbackAttempts()
              << ", rejected=" << inc.totalFullFallbackRejections()
              << ", steps with fallback=" << fallbackSteps << ")"
              << " | incremental_steps=" << inc.totalIncrementalSteps()
              << " | affected_total=" << inc.totalAffectedNetsRerouted()
              << "\n";
    std::cout << "  overlap_moves=" << overlapSteps << "/" << moves
              << " | evaluation_unrouted_sum=" << unroutedSum
              << " | final_committed_unrouted=" << inc.unroutedCount()
              << " | final_committed_bends=" << inc.totalBends() << "\n";
    printHistogram("failure_snapshots_non_overlap_moves", stepFailNonOverlap);
    printHistogram("failure_snapshots_overlap_moves", stepFailOverlap);
    printHistogram("new_failures_non_overlap_moves", newFailNonOverlap);
    printHistogram("new_failures_overlap_moves", newFailOverlap);

    // 3. Probe RouteCache hit rate on final perturbed layout (warmed by initial full routeAll).
    (void)Router::routeAll(nodes, nets, gridW, gridH, opts, &probeCache, &ws);
    std::cout << "route_cache_probe: hit_rate=" << std::fixed << std::setprecision(4)
              << probeCache.getHitRate() << " hits=" << probeCache.getHits()
              << " misses=" << probeCache.getMisses() << "\n";

    return 0;
}
