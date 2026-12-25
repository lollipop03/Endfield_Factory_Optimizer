/** @file CompactorLP.cpp - Mixed difference-constraint LP compaction orchestrator and bounded line folding. */
#include "optimizer/CompactorLP.h"
#include "optimizer/CompactorLPInternal.h"
#include "core/Debug.h"
#include "core/GameData.h"
#include "optimizer/ConstraintGeometry.h"
#include "optimizer/FixedOutlineGrid.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <utility>

namespace {

using namespace CompactorLPDetail;
using OptimizerGeometry::LayoutBounds;
using OptimizerGeometry::calcInteriorLayoutBounds;
using OptimizerGeometry::calcIOLinePenalty;
using OptimizerGeometry::calcOverlapArea;
using OptimizerGeometry::calcPowerPenalty;
using OptimizerGeometry::isExteriorWaterExtractor;

constexpr int kMaxFoldRouterChecks = 16;

int64_t calcValidEnergy(const std::vector<FacilityNode>& nodes,
                        const std::vector<LogicNet>& nets,
                        const std::vector<RoutedNet>& routes,
                        int alpha,
                        int zeta) {
    std::unordered_map<int, int> idToIdx;
    idToIdx.reserve(nodes.size() * 2 + 1);
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
        idToIdx[nodes[i].id] = i;
    }

    int wireLen = 0;
    int bends = 0;
    for (size_t e = 0; e < nets.size(); ++e) {
        const auto& net = nets[e];
        if (net.transport == TransportKind::UndergroundConduit) continue;
        auto itS = idToIdx.find(net.srcId);
        auto itD = idToIdx.find(net.dstId);
        if (itS == idToIdx.end() || itD == idToIdx.end()) continue;

        const auto& src = nodes[itS->second];
        const auto& dst = nodes[itD->second];
        int dist = std::abs(src.x - dst.x) + std::abs(src.y - dst.y);

        if (e < routes.size() && routes[e].success) {
            bends += routes[e].bends;
            const auto& srcOuts = src.getWorldOutputs();
            const auto& dstIns = dst.getWorldInputs();
            if (routes[e].srcPortIdx >= 0 && routes[e].srcPortIdx < static_cast<int>(srcOuts.size()) &&
                routes[e].dstPortIdx >= 0 && routes[e].dstPortIdx < static_cast<int>(dstIns.size())) {
                const auto& po = srcOuts[routes[e].srcPortIdx];
                const auto& pi = dstIns[routes[e].dstPortIdx];
                dist = std::abs(po.x - pi.x) + std::abs(po.y - pi.y);
            }
        }
        wireLen += dist;
    }

    return static_cast<int64_t>(alpha) * wireLen + static_cast<int64_t>(zeta) * bends;
}

struct BestSnapshot {
    std::vector<FacilityNode> nodes;
    std::vector<RoutedNet> routes;
    int gridW = 0;
    int gridH = 0;
    int64_t energy = std::numeric_limits<int64_t>::max();
    bool valid = false;

    int area() const noexcept { return gridW * gridH; }
};

bool isStrictlyBetter(int candW, int candH, int64_t candEnergy, const BestSnapshot& best) {
    if (!best.valid) return true;
    const int candArea = candW * candH;
    const int bestArea = best.area();
    return candArea < bestArea || (candArea == bestArea && candEnergy < best.energy);
}

bool haveNodesMoved(const std::vector<FacilityNode>& a, const std::vector<FacilityNode>& b) {
    if (a.size() != b.size()) return true;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].x != b[i].x || a[i].y != b[i].y) return true;
    }
    return false;
}

bool evaluateAndAccept(const std::vector<FacilityNode>& candNodes,
                       const std::vector<LogicNet>& nets,
                       const CompactorLP::Options& opts,
                       const std::vector<ActivePortExit>& refExits,
                       BestSnapshot& best,
                       int& routerCalls,
                       RouterWorkspace& workspace) {
    if (candNodes.empty()) return false;

    // Fast O(N) feasibility pre-checks before touching A* routing.
    if (calcOverlapArea(candNodes) > 0) return false;
    if (best.valid && calcPowerPenalty(candNodes, opts.ioLineConfig) > 0) return false;
    if (best.valid && calcIOLinePenalty(candNodes, opts.ioLineConfig, &nets, best.gridW, best.gridH) > 0) return false;

    const LayoutBounds bounds = calcInteriorLayoutBounds(candNodes, opts.ioLineConfig);
    if (bounds.minX < 0 || bounds.minY < 0) return false;

    int extMinW = bounds.maxX;
    int extMinH = bounds.maxY;
    if (opts.ioLineConfig && opts.ioLineConfig->isWolong()) {
        for (const auto& n : candNodes) {
            if (!isExternalFluidExtractorType(n.typeId)) continue;
            if (n.y == -n.getH() || n.y == best.gridH) {
                extMinW = std::max(extMinW, n.x + n.getW());
            }
            if (n.x == -n.getW() || n.x == best.gridW) {
                extMinH = std::max(extMinH, n.y + n.getH());
            }
            if (n.pinned) {
                if (n.x == best.gridW) extMinW = std::max(extMinW, best.gridW);
                if (n.y == best.gridH) extMinH = std::max(extMinH, best.gridH);
            }
            // Reserve 1 inward pipe-entry cell if an East/South pump would redock flush onto a building.
            const auto& outs = n.getWorldOutputs();
            for (const auto& po : outs) {
                if (po.kind != TransportKind::Pipe) continue;
                if (n.x == best.gridW && po.dx == -1) {
                    const int entryY = po.y;
                    for (const auto& other : candNodes) {
                        if (other.id == n.id || isExteriorWaterExtractor(other, opts.ioLineConfig)) continue;
                        if (other.x + other.getW() == bounds.maxX &&
                            entryY >= other.y && entryY < other.y + other.getH()) {
                            extMinW = std::max(extMinW, bounds.maxX + 1);
                            break;
                        }
                    }
                }
                if (n.y == best.gridH && po.dy == -1) {
                    const int entryX = po.x;
                    for (const auto& other : candNodes) {
                        if (other.id == n.id || isExteriorWaterExtractor(other, opts.ioLineConfig)) continue;
                        if (other.y + other.getH() == bounds.maxY &&
                            entryX >= other.x && entryX < other.x + other.getW()) {
                            extMinH = std::max(extMinH, bounds.maxY + 1);
                            break;
                        }
                    }
                }
            }
        }
    }

    const int minW = std::max(FixedOutlineGrid::MIN_DIMENSION, std::min(opts.minGridSize, best.gridW));
    const int minH = std::max(FixedOutlineGrid::MIN_DIMENSION, std::min(opts.minGridSize, best.gridH));

    // Include East/South active port exit extents so tight probe doesn't clip perimeter ports.
    int portMaxX = extMinW;
    int portMaxY = extMinH;
    for (const auto& ex : refExits) {
        if (ex.nodeIdx < 0 || ex.nodeIdx >= static_cast<int>(candNodes.size())) continue;
        if (isExteriorWaterExtractor(candNodes[ex.nodeIdx], opts.ioLineConfig)) continue;
        portMaxX = std::max(portMaxX, candNodes[ex.nodeIdx].x + ex.dxOff + 1);
        portMaxY = std::max(portMaxY, candNodes[ex.nodeIdx].y + ex.dyOff + 1);
    }

    const int tightW = opts.allowShrinkGrid
        ? std::clamp(std::max(extMinW, portMaxX), minW, best.gridW)
        : best.gridW;
    const int tightH = opts.allowShrinkGrid
        ? std::clamp(std::max(extMinH, portMaxY), minH, best.gridH)
        : best.gridH;

    if (extMinW > best.gridW || extMinH > best.gridH) return false;

    auto tryRouteAt = [&](int w, int h,
                          std::vector<FacilityNode>& outNodes,
                          std::vector<RoutedNet>& outRoutes) -> bool {
        if (extMinW > w || extMinH > h) return false;
        outNodes = candNodes;
        redockExteriorPumps(outNodes, best.gridW, best.gridH, w, h, opts.ioLineConfig);
        if (calcOverlapArea(outNodes) > 0) return false;
        if (calcPowerPenalty(outNodes, opts.ioLineConfig) > 0) return false;
        if (calcIOLinePenalty(outNodes, opts.ioLineConfig, &nets, w, h) > 0) return false;
        if (best.routes.size() == nets.size() && w <= best.gridW && h <= best.gridH &&
            areAllRoutesValid(best.routes, nets.size()) &&
            Router::verifyRouting(outNodes, nets, best.routes, w, h, opts.enableDynamicPorts).valid) {
            outRoutes = best.routes;
            return true;
        }
        ++routerCalls;
        outRoutes = Router::routeAll(outNodes, nets, w, h, opts.bendWeight, opts.enableDynamicPorts, nullptr, &workspace);
        return areAllRoutesValid(outRoutes, nets.size());
    };

    int chosenW = tightW;
    int chosenH = tightH;
    std::vector<FacilityNode> chosenNodes;
    std::vector<RoutedNet> candRoutes;

    bool routed = tryRouteAt(tightW, tightH, chosenNodes, candRoutes);
    if (!routed && opts.allowShrinkGrid && (tightW < best.gridW || tightH < best.gridH)) {
        // Fallback: allow perimeter belt detour inside current best box, then tighten to actual belt bounds.
        if (tryRouteAt(best.gridW, best.gridH, chosenNodes, candRoutes)) {
            int reqW = extMinW;
            int reqH = extMinH;
            for (const auto& r : candRoutes) {
                if (r.transport == TransportKind::UndergroundConduit) continue;
                for (size_t pi = 0; pi < r.path.size(); ++pi) {
                    const auto& pt = r.path[pi];
                    if (pi == 0 && (pt.x < 0 || pt.y < 0 || pt.x >= best.gridW || pt.y >= best.gridH)) {
                        continue; // Exterior water extractor source port sits outside the grid border
                    }
                    reqW = std::max(reqW, pt.x + 1);
                    reqH = std::max(reqH, pt.y + 1);
                }
            }
            reqW = std::clamp(reqW, minW, best.gridW);
            reqH = std::clamp(reqH, minH, best.gridH);

            if (reqW < best.gridW || reqH < best.gridH) {
                std::vector<FacilityNode> verifiedNodes;
                std::vector<RoutedNet> verifiedRoutes;
                if (tryRouteAt(reqW, reqH, verifiedNodes, verifiedRoutes)) {
                    chosenW = reqW;
                    chosenH = reqH;
                    chosenNodes = std::move(verifiedNodes);
                    candRoutes = std::move(verifiedRoutes);
                    routed = true;
                } else {
                    chosenW = best.gridW;
                    chosenH = best.gridH;
                    routed = true;
                }
            } else {
                chosenW = best.gridW;
                chosenH = best.gridH;
                routed = true;
            }
        }
    }

    if (!routed) return false;

    const int64_t candEnergy = calcValidEnergy(chosenNodes, nets, candRoutes, opts.alpha, opts.zeta);
    if (!isStrictlyBetter(chosenW, chosenH, candEnergy, best)) {
        return false;
    }

    best.nodes = std::move(chosenNodes);
    best.routes = std::move(candRoutes);
    best.gridW = chosenW;
    best.gridH = chosenH;
    best.energy = candEnergy;
    best.valid = true;
    return true;
}

bool runLPStage(const std::vector<LogicNet>& nets,
                const CompactorLP::Options& opts,
                bool reserveCorridors,
                bool reservePortKeepouts,
                int maxPassesPerBranch,
                BestSnapshot& best,
                int& lpPassesRun,
                int& routerCalls,
                RouterWorkspace& workspace) {
    bool stageImproved = false;
    const auto baseNodes = best.nodes;
    const auto baseRoutes = best.routes;
    const auto baseExits = extractActivePortExits(baseNodes, nets, best.valid ? &baseRoutes : nullptr);

    auto runBranch = [&](bool firstX) {
        std::vector<FacilityNode> cand = baseNodes;
        bool movedAny = false;
        bool firstPassDone = false;

        for (int iter = 0; iter < maxPassesPerBranch; ++iter) {
            const std::vector<RoutedNet>* routesForFirst = (!firstPassDone && best.valid) ? &baseRoutes : nullptr;
            const bool c1 = compact1D(cand, baseExits, routesForFirst, opts.ioLineConfig,
                                      best.gridW, best.gridH, firstX,
                                      reserveCorridors && (routesForFirst != nullptr),
                                      reservePortKeepouts);
            ++lpPassesRun;
            firstPassDone = true;

            const bool c2 = compact1D(cand, baseExits, nullptr, opts.ioLineConfig,
                                      best.gridW, best.gridH, !firstX,
                                      false,
                                      reservePortKeepouts);
            ++lpPassesRun;
            if (!c1 && !c2) break;
            movedAny = true;
        }

        if (movedAny && haveNodesMoved(cand, best.nodes)) {
            static const std::vector<ActivePortExit> kNoExits;
            const auto& evalExits = reservePortKeepouts ? baseExits : kNoExits;
            if (evaluateAndAccept(cand, nets, opts, evalExits, best, routerCalls, workspace)) {
                stageImproved = true;
                return true;
            }
        }
        return false;
    };

    const bool xyAccepted = runBranch(opts.startWithX);
    if (opts.mode == CompactorLP::Mode::FullFinal) {
        const bool yxAccepted = runBranch(!opts.startWithX);

        // If neither combined 2-axis branch succeeded on Stage 1, probe single axes independently.
        if (!xyAccepted && !yxAccepted && reserveCorridors) {
            for (bool axisX : {opts.startWithX, !opts.startWithX}) {
                std::vector<FacilityNode> cand = baseNodes;
                const bool moved = compact1D(cand, baseExits, best.valid ? &baseRoutes : nullptr,
                                             opts.ioLineConfig, best.gridW, best.gridH, axisX,
                                             true, reservePortKeepouts);
                ++lpPassesRun;
                if (moved && haveNodesMoved(cand, best.nodes)) {
                    if (evaluateAndAccept(cand, nets, opts, baseExits, best, routerCalls, workspace)) {
                        stageImproved = true;
                    }
                }
            }
        }
    }

    return stageImproved;
}

int foldEmptyLines(const std::vector<LogicNet>& nets,
                   const CompactorLP::Options& opts,
                   BestSnapshot& best,
                   int& routerCalls,
                   RouterWorkspace& workspace) {
    if (!best.valid || best.nodes.empty()) return 0;

    int totalFolded = 0;
    int budget = kMaxFoldRouterChecks;

    for (bool isXAxis : {true, false}) {
        if (budget <= 0) break;

        const LayoutBounds bounds = calcInteriorLayoutBounds(best.nodes, opts.ioLineConfig);
        const int lineEnd = (isXAxis ? bounds.maxX : bounds.maxY) - 1;
        if (lineEnd < 0) continue;

        bool hasPinnedBoundaryExtractor = false;
        if (opts.ioLineConfig && opts.ioLineConfig->isWolong()) {
            for (const auto& n : best.nodes) {
                if (!n.pinned || !isExternalFluidExtractorType(n.typeId)) continue;
                if ((isXAxis && n.x == best.gridW) || (!isXAxis && n.y == best.gridH)) {
                    hasPinnedBoundaryExtractor = true;
                    break;
                }
            }
        }
        if (hasPinnedBoundaryExtractor) continue;

        auto isExteriorLockedOnAxis = [&](const FacilityNode& n) {
            if (!isExteriorWaterExtractor(n, opts.ioLineConfig)) return false;
            return isXAxis
                ? (n.x < 0 || n.x >= best.gridW)
                : (n.y < 0 || n.y >= best.gridH);
        };

        const auto corridorGrid = buildCorridorGrid(best.routes, best.gridW, best.gridH);
        const auto activeExits = extractActivePortExits(best.nodes, nets, &best.routes);

        std::vector<int> safeLines;
        std::vector<int> beltLines;
        for (int line = 0; line <= lineEnd; ++line) {
            bool occupied = false;
            for (const auto& n : best.nodes) {
                if (isExteriorLockedOnAxis(n)) continue;
                const int start = isXAxis ? n.x : n.y;
                const int size = isXAxis ? n.getW() : n.getH();
                if (start <= line && line < start + size) {
                    occupied = true;
                    break;
                }
                if (n.pinned && start > line) {
                    occupied = true;
                    break;
                }
            }
            if (occupied) continue;

            // Check if any parallel or turn belt/pipe occupies this empty line.
            bool hasBlockingLine = false;
            if (!corridorGrid.empty()) {
                if (isXAxis && line < best.gridW) {
                    constexpr uint8_t kVertBlock = kBeltVert | kBeltTurn | kPipeVert | kPipeTurn;
                    for (int y = 0; y < best.gridH; ++y) {
                        if ((corridorGrid[static_cast<size_t>(y) * best.gridW + line] & kVertBlock) != 0) {
                            hasBlockingLine = true;
                            break;
                        }
                    }
                } else if (!isXAxis && line < best.gridH) {
                    constexpr uint8_t kHorzBlock = kBeltHorz | kBeltTurn | kPipeHorz | kPipeTurn;
                    const size_t rowBase = static_cast<size_t>(line) * best.gridW;
                    for (int x = 0; x < best.gridW; ++x) {
                        if ((corridorGrid[rowBase + x] & kHorzBlock) != 0) {
                            hasBlockingLine = true;
                            break;
                        }
                    }
                }
            }

            // Avoid batch-folding line 0 if an active port exits onto line 0.
            if (line == 0 && !hasBlockingLine) {
                for (const auto& ex : activeExits) {
                    const int coord = isXAxis
                        ? (best.nodes[ex.nodeIdx].x + ex.dxOff)
                        : (best.nodes[ex.nodeIdx].y + ex.dyOff);
                    if (coord == 0) {
                        hasBlockingLine = true;
                        break;
                    }
                }
            }

            if (hasBlockingLine) {
                beltLines.push_back(line);
            } else {
                safeLines.push_back(line);
            }
        }

        // Group A: batch-fold all belt-free / crossing-only empty lines with 1 router check.
        if (!safeLines.empty() && budget > 0) {
            std::vector<FacilityNode> cand = best.nodes;
            bool moved = false;
            for (auto& n : cand) {
                if (n.pinned || isExteriorLockedOnAxis(n)) continue;
                int& axis = isXAxis ? n.x : n.y;
                int shift = 0;
                for (int sl : safeLines) {
                    if (sl < axis) ++shift;
                }
                if (shift > 0) {
                    axis -= shift;
                    n.invalidatePortCache();
                    moved = true;
                }
            }
            if (moved) {
                --budget;
                if (evaluateAndAccept(cand, nets, opts, activeExits, best, routerCalls, workspace)) {
                    totalFolded += static_cast<int>(safeLines.size());
                    // Shift remaining beltLine coordinates down by the number of folded safeLines below them.
                    for (int& bl : beltLines) {
                        int shift = 0;
                        for (int sl : safeLines) {
                            if (sl < bl) ++shift;
                        }
                        bl -= shift;
                    }
                    safeLines.clear();
                } else {
                    // Fallback: probe individually in Group B.
                    beltLines.insert(beltLines.end(), safeLines.begin(), safeLines.end());
                    std::sort(beltLines.begin(), beltLines.end());
                }
            }
        }

        // Group B: monotonic high-to-low single pass (folding high index never shifts lower indices).
        for (auto it = beltLines.rbegin(); it != beltLines.rend() && budget > 0; ++it) {
            const int line = *it;
            std::vector<FacilityNode> cand = best.nodes;
            bool moved = false;
            for (auto& n : cand) {
                if (n.pinned || isExteriorLockedOnAxis(n)) continue;
                int& axis = isXAxis ? n.x : n.y;
                if (axis > line) {
                    axis -= 1;
                    n.invalidatePortCache();
                    moved = true;
                }
            }
            if (!moved) continue;

            // Fast O(N) pre-checks do not consume router budget.
            if (calcOverlapArea(cand) > 0 ||
                calcPowerPenalty(cand, opts.ioLineConfig) > 0 ||
                calcIOLinePenalty(cand, opts.ioLineConfig, &nets, best.gridW, best.gridH) > 0) {
                continue;
            }

            --budget;
            const auto curExits = extractActivePortExits(best.nodes, nets, &best.routes);
            if (evaluateAndAccept(cand, nets, opts, curExits, best, routerCalls, workspace)) {
                ++totalFolded;
                DEBUG_LOG("LP", "Folded " << (isXAxis ? "column" : "row")
                          << " " << line << " -> grid " << best.gridW << "x" << best.gridH);
            }
        }
    }

    return totalFolded;
}


} // namespace

CompactorLP::Result CompactorLP::compact(std::vector<FacilityNode>& nodes,
                                         const std::vector<LogicNet>& nets,
                                         const Options& options) {
    Result res;
    if (nodes.empty()) {
        res.valid = true;
        res.gridW = options.gridW;
        res.gridH = options.gridH;
        return res;
    }

    const LayoutBounds initBounds = calcInteriorLayoutBounds(nodes, options.ioLineConfig);
    const int initW = (options.gridW > 0) ? options.gridW : std::max(1, initBounds.maxX);
    const int initH = (options.gridH > 0) ? options.gridH : std::max(1, initBounds.maxY);

    BestSnapshot best;
    best.nodes = nodes;
    best.gridW = initW;
    best.gridH = initH;

    // Establish baseline validity and routes.
    const bool geomValid = (initBounds.minX >= 0 && initBounds.minY >= 0 &&
                            initBounds.maxX <= initW && initBounds.maxY <= initH &&
                            calcOverlapArea(nodes) == 0 &&
                            calcPowerPenalty(nodes, options.ioLineConfig) == 0 &&
                            calcIOLinePenalty(nodes, options.ioLineConfig, &nets, initW, initH) == 0);

    RouterWorkspace lpWorkspace;

    if (nets.empty()) {
        best.valid = geomValid;
    } else if (options.initialRoutes != nullptr && areAllRoutesValid(*options.initialRoutes, nets.size())) {
        best.routes = *options.initialRoutes;
        best.valid = geomValid;
    } else if (geomValid && options.mode == Mode::FullFinal) {
        ++res.routerCalls;
        best.routes = Router::routeAll(nodes, nets, initW, initH,
                                       options.bendWeight, options.enableDynamicPorts, nullptr, &lpWorkspace);
        best.valid = areAllRoutesValid(best.routes, nets.size());
    }

    if (best.valid) {
        best.energy = calcValidEnergy(best.nodes, nets, best.routes, options.alpha, options.zeta);
    }

    const int startArea = best.area();
    const int64_t startEnergy = best.energy;
    const bool startValid = best.valid;

    DEBUG_LOG("LP", "Starting LP compaction (" << (options.mode == Mode::FastInProgress ? "Fast" : "Final")
              << ") | nodes=" << nodes.size() << " | grid=" << initW << "x" << initH
              << " | valid=" << (startValid ? "yes" : "no"));

    if (options.mode == Mode::FastInProgress) {
        // Ultra-fast Stage 1: 1 alternating pass; 0 router calls if unchanged, <=1 if moved.
        runLPStage(nets, options, /*reserveCorridors=*/true, /*reservePortKeepouts=*/true,
                   /*maxPassesPerBranch=*/1, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
    } else {
        // FullFinal multi-stage pipeline with monotone acceptance.
        // Snap any trailing unused grid margin first when allowShrinkGrid is enabled.
        if (options.allowShrinkGrid && best.valid &&
            (initBounds.maxX < best.gridW || initBounds.maxY < best.gridH)) {
            const auto initExits = extractActivePortExits(best.nodes, nets, &best.routes);
            evaluateAndAccept(best.nodes, nets, options, initExits, best, res.routerCalls, lpWorkspace);
        }

        // Stage 1: Corridor + Port-Keepout LP (up to 2 outer rounds refreshing routes).
        for (int round = 0; round < 2; ++round) {
            if (!runLPStage(nets, options, /*reserveCorridors=*/true, /*reservePortKeepouts=*/true,
                            /*maxPassesPerBranch=*/6, best, res.lpPassesRun, res.routerCalls, lpWorkspace)) {
                break;
            }
        }

        // Stage 2a: Relaxed-corridor LP (keeps active port-exit keepouts, power, IO, Wolong).
        runLPStage(nets, options, /*reserveCorridors=*/false, /*reservePortKeepouts=*/true,
                   /*maxPassesPerBranch=*/6, best, res.lpPassesRun, res.routerCalls, lpWorkspace);

        // Stage 2b: Dynamic-port LP probe (allows router to rebind ports to free sides).
        if (options.enableDynamicPorts) {
            runLPStage(nets, options, /*reserveCorridors=*/false, /*reservePortKeepouts=*/false,
                       /*maxPassesPerBranch=*/6, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
        }

        // Stage 3: Smart bounded empty-line folding (evolved from feat/28-LPc).
        const int folded = foldEmptyLines(nets, options, best, res.routerCalls, lpWorkspace);
        res.linesFolded += folded;

        // Stage 4: Follow-up LP if folding opened new cross-axis alignment.
        if (folded > 0) {
            runLPStage(nets, options, /*reserveCorridors=*/true, /*reservePortKeepouts=*/true,
                       /*maxPassesPerBranch=*/4, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
            runLPStage(nets, options, /*reserveCorridors=*/false, /*reservePortKeepouts=*/true,
                       /*maxPassesPerBranch=*/4, best, res.lpPassesRun, res.routerCalls, lpWorkspace);
        }
    }

    res.valid = best.valid;
    res.gridW = best.gridW;
    res.gridH = best.gridH;
    res.energy = best.energy;
    res.routes = std::move(best.routes);
    res.moved = haveNodesMoved(nodes, best.nodes);
    res.improved = best.valid && (!startValid ||
                                  best.area() < startArea ||
                                  (best.area() == startArea && best.energy < startEnergy));

    if (res.improved) {
        nodes = std::move(best.nodes);
    }

    DEBUG_LOG("LP", "LP complete | improved=" << (res.improved ? "yes" : "no")
              << " | grid=" << res.gridW << "x" << res.gridH
              << " | folded=" << res.linesFolded
              << " | routerCalls=" << res.routerCalls);
    return res;
}

void CompactorLP::compact(std::vector<FacilityNode>& nodes, const std::vector<LogicNet>& nets) {
    Options opts;
    opts.mode = Mode::FullFinal;
    opts.allowShrinkGrid = true;
    opts.minGridSize = FixedOutlineGrid::MIN_DIMENSION;
    (void)compact(nodes, nets, opts);
}
