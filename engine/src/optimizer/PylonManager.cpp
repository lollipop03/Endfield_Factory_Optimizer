/**
 * @file PylonManager.cpp
 * @brief Stage-boundary automatic Electric/Xiranite Pylon starvation repair and compaction pruning.
 */

#include "optimizer/PylonManager.h"
#include "core/Debug.h"
#include "core/GameData.h"
#include "optimizer/ConstraintGeometry.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>

namespace PylonManager {

namespace {

using OptimizerGeometry::LayoutBounds;
using OptimizerGeometry::calcInteriorLayoutBounds;
using OptimizerGeometry::calcIOLinePenalty;
using OptimizerGeometry::calcOverlapArea;
using OptimizerGeometry::calcPowerPenalty;
using OptimizerGeometry::getNodePowerSupplyReach;
using OptimizerGeometry::getPylonReach;
using OptimizerGeometry::isExteriorWaterExtractor;
using OptimizerGeometry::isNodePoweredByPylon;

// Conservative powered building footprint area (in cells) plausibly coverable by a single 12x12 pylon.
constexpr int kConservativePoweredAreaPerPylon = 180;
constexpr int kMaxGridExpansionRounds = 4;
constexpr int kMaxRouteRetryCandidates = 5;

bool nodeNeedsPower(const FacilityNode& n, const IOLineConfig* ioCfg) {
    if (getNodePowerSupplyReach(n) > 0) return false;
    if (isExteriorWaterExtractor(n, ioCfg)) return false;
    const auto* ft = GameData::instance().getFacilityType(n.typeId);
    return ft != nullptr && ft->powerConsumption > 0;
}

int nextAvailableNodeId(const std::vector<FacilityNode>& nodes) {
    int maxId = -1;
    for (const auto& n : nodes) {
        if (n.id > maxId) maxId = n.id;
    }
    return maxId + 1;
}

FacilityNode makePylonNode(int id, const std::string& typeId, int x, int y) {
    FacilityNode node;
    node.id = id;
    node.typeId = typeId;
    node.x = x;
    node.y = y;
    node.rotation = 0;
    node.pinned = false;
    if (const auto* ft = GameData::instance().getFacilityType(typeId)) {
        node.baseW = ft->gridW;
        node.baseH = ft->gridH;
    } else {
        node.baseW = 2;
        node.baseH = 2;
    }
    return node;
}

void getPylonSpec(const std::string& typeId, int& outW, int& outH, int& outReach) {
    outW = 2;
    outH = 2;
    outReach = getPylonReach();
    if (const auto* ft = GameData::instance().getFacilityType(typeId)) {
        outW = std::max(1, ft->gridW);
        outH = std::max(1, ft->gridH);
        if (ft->powerSupplyReach > 0) {
            outReach = ft->powerSupplyReach;
        }
    }
}

bool areAllRoutesValid(const std::vector<RoutedNet>& routes, size_t expectedCount) {
    if (expectedCount == 0) return true;
    if (routes.size() != expectedCount) return false;
    for (const auto& r : routes) {
        if (!r.success) return false;
    }
    return true;
}

int countUnrouted(const std::vector<RoutedNet>& routes, size_t expectedCount) {
    int ok = 0;
    for (const auto& r : routes) {
        if (r.success) ++ok;
    }
    return std::max(0, static_cast<int>(expectedCount) - ok);
}

bool isPoweredByAny(const FacilityNode& target, const std::vector<const FacilityNode*>& pylons) {
    for (const auto* p : pylons) {
        if (isNodePoweredByPylon(target, *p)) return true;
    }
    return false;
}

struct PlacementCandidate {
    bool found = false;
    int x = 0;
    int y = 0;
    int overlapCells = std::numeric_limits<int>::max();
    int coveredCount = 0;
    int bboxGrowth = std::numeric_limits<int>::max();
    int routePenalty = std::numeric_limits<int>::max();
    int64_t centroidDist = std::numeric_limits<int64_t>::max();
};

bool isBetterCandidate(const PlacementCandidate& a, const PlacementCandidate& b) {
    if (!b.found) return true;
    if (a.overlapCells != b.overlapCells) return a.overlapCells < b.overlapCells;
    if (a.coveredCount != b.coveredCount) return a.coveredCount > b.coveredCount;
    if (a.bboxGrowth != b.bboxGrowth) return a.bboxGrowth < b.bboxGrowth;
    if (a.routePenalty != b.routePenalty) return a.routePenalty < b.routePenalty;
    if (a.centroidDist != b.centroidDist) return a.centroidDist < b.centroidDist;
    if (a.y != b.y) return a.y < b.y;
    return a.x < b.x;
}

PlacementCandidate findBestPylonPlacement(
    const std::vector<FacilityNode>& existingNodes,
    const std::vector<const FacilityNode*>& uncoveredTargets,
    int gridW,
    int gridH,
    int pylonW,
    int pylonH,
    int pylonReach,
    const IOLineConfig* ioCfg,
    const std::vector<RoutedNet>* routedNets,
    bool allowOverlap,
    bool forbidRoutedCells,
    const std::vector<std::pair<int, int>>* excludedCoords = nullptr) {
    PlacementCandidate best;
    if (uncoveredTargets.empty() || gridW < pylonW || gridH < pylonH) {
        return best;
    }

    const int maxValidX = gridW - pylonW;
    const int maxValidY = gridH - pylonH;

    // Exact union of candidate coordinates that can cover at least one uncovered target.
    int scanMinX = maxValidX + 1;
    int scanMaxX = -1;
    int scanMinY = maxValidY + 1;
    int scanMaxY = -1;
    for (const auto* t : uncoveredTargets) {
        const int loX = std::max(0, t->x - (pylonW + pylonReach - 1));
        const int hiX = std::min(maxValidX, t->x + t->getW() + pylonReach - 1);
        const int loY = std::max(0, t->y - (pylonH + pylonReach - 1));
        const int hiY = std::min(maxValidY, t->y + t->getH() + pylonReach - 1);
        if (loX <= hiX && loY <= hiY) {
            scanMinX = std::min(scanMinX, loX);
            scanMaxX = std::max(scanMaxX, hiX);
            scanMinY = std::min(scanMinY, loY);
            scanMaxY = std::max(scanMaxY, hiY);
        }
    }
    if (scanMinX > scanMaxX || scanMinY > scanMaxY) {
        return best;
    }

    const size_t gridCells = static_cast<size_t>(gridW) * static_cast<size_t>(gridH);
    std::vector<uint8_t> blocked(gridCells, 0);
    std::vector<uint8_t> routeCost(gridCells, 0);
    std::vector<uint8_t> routedBeltOrPipe(gridCells, 0);

    for (const auto& n : existingNodes) {
        if (isExteriorWaterExtractor(n, ioCfg)) continue;
        const int x0 = std::max(0, n.x);
        const int y0 = std::max(0, n.y);
        const int x1 = std::min(gridW, n.x + n.getW());
        const int y1 = std::min(gridH, n.y + n.getH());
        for (int y = y0; y < y1; ++y) {
            const size_t rowBase = static_cast<size_t>(y) * gridW;
            for (int x = x0; x < x1; ++x) {
                blocked[rowBase + x] = 1;
            }
        }
        // Softly avoid blocking active port exit cells when free alternatives exist.
        auto markPortExits = [&](const std::vector<Port>& ports) {
            for (const auto& p : ports) {
                const int ex = p.x + p.dx;
                const int ey = p.y + p.dy;
                if (ex >= 0 && ex < gridW && ey >= 0 && ey < gridH) {
                    const size_t idx = static_cast<size_t>(ey) * gridW + ex;
                    if (routeCost[idx] < 1) routeCost[idx] = 1;
                }
            }
        };
        markPortExits(n.getWorldInputs());
        markPortExits(n.getWorldOutputs());
    }

    if (routedNets != nullptr) {
        for (const auto& r : *routedNets) {
            if (!r.success || r.transport == TransportKind::UndergroundConduit) continue;
            if (r.path.size() <= 2) continue;
            for (size_t i = 1; i + 1 < r.path.size(); ++i) {
                const int rx = r.path[i].x;
                const int ry = r.path[i].y;
                if (rx >= 0 && rx < gridW && ry >= 0 && ry < gridH) {
                    const size_t idx = static_cast<size_t>(ry) * gridW + rx;
                    routeCost[idx] = std::max<uint8_t>(routeCost[idx], 4);
                    routedBeltOrPipe[idx] = 1;
                }
            }
        }
    }

    const LayoutBounds bounds = calcInteriorLayoutBounds(existingNodes, ioCfg);
    const int curMaxX = std::max(0, bounds.maxX);
    const int curMaxY = std::max(0, bounds.maxY);
    const int curArea = curMaxX * curMaxY;

    auto isExcluded = [&](int px, int py) {
        if (!excludedCoords) return false;
        for (const auto& coord : *excludedCoords) {
            if (coord.first == px && coord.second == py) return true;
        }
        return false;
    };

    for (int py = scanMinY; py <= scanMaxY; ++py) {
        for (int px = scanMinX; px <= scanMaxX; ++px) {
            if (isExcluded(px, py)) continue;

            int overlapCells = 0;
            int routePen = 0;
            bool hitsRoute = false;
            for (int dy = 0; dy < pylonH; ++dy) {
                const size_t rowBase = static_cast<size_t>(py + dy) * gridW + px;
                for (int dx = 0; dx < pylonW; ++dx) {
                    const size_t idx = rowBase + dx;
                    if (blocked[idx]) ++overlapCells;
                    if (routedBeltOrPipe[idx]) hitsRoute = true;
                    routePen += routeCost[idx];
                }
            }
            if (!allowOverlap && overlapCells > 0) continue;
            if (forbidRoutedCells && hitsRoute) continue;

            const int rangeX0 = px - pylonReach;
            const int rangeY0 = py - pylonReach;
            const int rangeX1 = px + pylonW + pylonReach;
            const int rangeY1 = py + pylonH + pylonReach;

            int covered = 0;
            int64_t sum2Cx = 0;
            int64_t sum2Cy = 0;
            for (const auto* t : uncoveredTargets) {
                const int tx0 = t->x;
                const int ty0 = t->y;
                const int tx1 = tx0 + t->getW();
                const int ty1 = ty0 + t->getH();
                if (tx0 < rangeX1 && tx1 > rangeX0 && ty0 < rangeY1 && ty1 > rangeY0) {
                    ++covered;
                    sum2Cx += static_cast<int64_t>(tx0) + tx1;
                    sum2Cy += static_cast<int64_t>(ty0) + ty1;
                }
            }
            if (covered == 0) continue;

            const int newMaxX = std::max(curMaxX, px + pylonW);
            const int newMaxY = std::max(curMaxY, py + pylonH);
            const int bboxGrowth = std::max(0, newMaxX * newMaxY - curArea);

            const int64_t p2Cx = static_cast<int64_t>(2 * px + pylonW);
            const int64_t p2Cy = static_cast<int64_t>(2 * py + pylonH);
            const int64_t centroidDist =
                std::llabs(static_cast<int64_t>(covered) * p2Cx - sum2Cx) +
                std::llabs(static_cast<int64_t>(covered) * p2Cy - sum2Cy);

            PlacementCandidate cand;
            cand.found = true;
            cand.x = px;
            cand.y = py;
            cand.overlapCells = overlapCells;
            cand.coveredCount = covered;
            cand.bboxGrowth = bboxGrowth;
            cand.routePenalty = routePen;
            cand.centroidDist = centroidDist;

            if (isBetterCandidate(cand, best)) {
                best = cand;
            }
        }
    }

    return best;
}

std::vector<const FacilityNode*> collectUncoveredPowered(
    const std::vector<FacilityNode>& nodes,
    const IOLineConfig* ioCfg,
    bool pinnedTargetsOnly = false) {
    std::vector<const FacilityNode*> pylons;
    pylons.reserve(nodes.size());
    for (const auto& n : nodes) {
        if (getNodePowerSupplyReach(n) > 0) pylons.push_back(&n);
    }

    std::vector<const FacilityNode*> uncovered;
    uncovered.reserve(nodes.size());
    for (const auto& n : nodes) {
        if (!nodeNeedsPower(n, ioCfg)) continue;
        if (pinnedTargetsOnly && !n.pinned) continue;
        if (!isPoweredByAny(n, pylons)) {
            uncovered.push_back(&n);
        }
    }
    return uncovered;
}

int estimateMinPylonsForTargets(const std::vector<FacilityNode>& obstacles,
                                const std::vector<const FacilityNode*>& targets,
                                const std::string& pylonType,
                                int gridW,
                                int gridH,
                                int pylonW,
                                int pylonH,
                                int pylonReach,
                                const IOLineConfig* ioCfg) {
    if (targets.empty()) return 0;

    std::vector<FacilityNode> simNodes = obstacles;
    std::vector<const FacilityNode*> remaining = targets;
    int needed = 0;

    while (!remaining.empty()) {
        PlacementCandidate cand = findBestPylonPlacement(
            simNodes, remaining, gridW, gridH, pylonW, pylonH, pylonReach,
            ioCfg, nullptr, /*allowOverlap=*/false, /*forbidRoutedCells=*/false);
        if (!cand.found) {
            cand = findBestPylonPlacement(
                simNodes, remaining, gridW, gridH, pylonW, pylonH, pylonReach,
                ioCfg, nullptr, /*allowOverlap=*/true, /*forbidRoutedCells=*/false);
        }
        if (!cand.found) break;

        FacilityNode placed = makePylonNode(-1, pylonType, cand.x, cand.y);
        placed.baseW = pylonW;
        placed.baseH = pylonH;
        simNodes.push_back(placed);
        ++needed;

        remaining.erase(
            std::remove_if(remaining.begin(), remaining.end(),
                           [&](const FacilityNode* t) { return isNodePoweredByPylon(*t, placed); }),
            remaining.end());
    }
    return needed;
}

void redockExteriorPumpsOnExpand(std::vector<FacilityNode>& nodes,
                                 int oldW, int oldH,
                                 int newW, int newH,
                                 const IOLineConfig* ioCfg) {
    if (!ioCfg || !ioCfg->isWolong()) return;
    for (auto& n : nodes) {
        if (n.pinned || !isExternalFluidExtractorType(n.typeId)) continue;
        if (newW != oldW && n.x == oldW) {
            n.x = newW;
            n.invalidatePortCache();
        }
        if (newH != oldH && n.y == oldH) {
            n.y = newH;
            n.invalidatePortCache();
        }
    }
}

} // namespace

std::string selectPylonType(const std::vector<FacilityNode>& nodes,
                            const IOLineConfig* ioCfg) {
    if (!ioCfg || !ioCfg->isWolong()) {
        return PYLON_ID;
    }

    bool sawElectric = false;
    for (const auto& n : nodes) {
        if (n.typeId == XIRANITE_PYLON_ID) return XIRANITE_PYLON_ID;
        if (n.typeId == PYLON_ID) sawElectric = true;
    }
    return sawElectric ? PYLON_ID : XIRANITE_PYLON_ID;
}

int bootstrapForStarvation(std::vector<FacilityNode>& nodes,
                           const FixedOutlineGrid& grid,
                           const IOLineConfig* ioCfg) {
    int poweredCount = 0;
    int existingPylons = 0;
    int existingUnpinnedPylons = 0;
    std::vector<const FacilityNode*> pinnedPylons;
    for (const auto& n : nodes) {
        if (getNodePowerSupplyReach(n) > 0) {
            ++existingPylons;
            if (n.pinned) pinnedPylons.push_back(&n);
            else ++existingUnpinnedPylons;
        } else if (nodeNeedsPower(n, ioCfg)) {
            ++poweredCount;
        }
    }
    if (poweredCount == 0) return 0;
    if (calcPowerPenalty(nodes, ioCfg) == 0) return 0;

    const std::string pylonType = selectPylonType(nodes, ioCfg);
    int pylonW = 2, pylonH = 2, pylonReach = getPylonReach();
    getPylonSpec(pylonType, pylonW, pylonH, pylonReach);

    int targetAdditions = 0;
    bool prioritizePinned = false;

    if (existingPylons == 0) {
        // Zero pylons with powered machines: cover initial layout greedily so SA can reach validity.
        targetAdditions = std::numeric_limits<int>::max();
    } else {
        // Check pinned-node starvation (pinned machines cannot move closer to existing pylons).
        std::vector<FacilityNode> pinnedObstacles;
        std::vector<const FacilityNode*> pinnedUnpoweredTargets;
        int totalUnpinnedCoveredArea = 0;
        for (const auto& n : nodes) {
            if (n.pinned && !isExteriorWaterExtractor(n, ioCfg)) {
                pinnedObstacles.push_back(n);
            }
            if (!nodeNeedsPower(n, ioCfg)) continue;
            if (isPoweredByAny(n, pinnedPylons)) continue;
            totalUnpinnedCoveredArea += n.getW() * n.getH();
            if (n.pinned) {
                pinnedUnpoweredTargets.push_back(&n);
            }
        }

        const int pinnedNeed = estimateMinPylonsForTargets(
            pinnedObstacles, pinnedUnpoweredTargets, pylonType, grid.width, grid.height,
            pylonW, pylonH, pylonReach, ioCfg);
        const int areaNeed = (totalUnpinnedCoveredArea > 0)
            ? ((totalUnpinnedCoveredArea - 1) / kConservativePoweredAreaPerPylon + 1)
            : 0;
        const int minUnpinnedNeeded = std::max(pinnedNeed, areaNeed);
        if (existingUnpinnedPylons >= minUnpinnedNeeded) {
            return 0;
        }
        targetAdditions = minUnpinnedNeeded - existingUnpinnedPylons;
        prioritizePinned = (pinnedNeed > existingUnpinnedPylons);
    }

    int added = 0;
    const int maxAdditions = std::min(targetAdditions, poweredCount);
    while (added < maxAdditions) {
        std::vector<const FacilityNode*> uncovered =
            prioritizePinned ? collectUncoveredPowered(nodes, ioCfg, /*pinnedTargetsOnly=*/true)
                             : std::vector<const FacilityNode*>{};
        if (uncovered.empty()) {
            uncovered = collectUncoveredPowered(nodes, ioCfg, /*pinnedTargetsOnly=*/false);
        }
        if (uncovered.empty()) break;

        PlacementCandidate cand = findBestPylonPlacement(
            nodes, uncovered, grid.width, grid.height, pylonW, pylonH, pylonReach,
            ioCfg, nullptr, /*allowOverlap=*/false, /*forbidRoutedCells=*/false);
        if (!cand.found) {
            // During pre-SA bootstrap, allow overlap fallback so SA can separate nodes cleanly.
            cand = findBestPylonPlacement(
                nodes, uncovered, grid.width, grid.height, pylonW, pylonH, pylonReach,
                ioCfg, nullptr, /*allowOverlap=*/true, /*forbidRoutedCells=*/false);
        }
        if (!cand.found) break;

        nodes.push_back(makePylonNode(nextAvailableNodeId(nodes), pylonType, cand.x, cand.y));
        ++added;
    }

    if (added > 0) {
        DEBUG_LOG("PYLON", "Pre-SA starvation bootstrap added " << added
                  << " pylon(s) of type " << pylonType);
    }
    return added;
}

int repairStarvation(std::vector<FacilityNode>& nodes,
                     const std::vector<LogicNet>& nets,
                     FixedOutlineGrid& grid,
                     const IOLineConfig* ioCfg,
                     const RouterOptions& routerOpts,
                     std::vector<RoutedNet>* routedNets,
                     bool allowGridExpand) {
    const int origPowerPenalty = calcPowerPenalty(nodes, ioCfg);
    if (origPowerPenalty == 0) return 0;

    int poweredCount = 0;
    for (const auto& n : nodes) {
        if (nodeNeedsPower(n, ioCfg)) ++poweredCount;
    }
    if (poweredCount == 0) return 0;

    const int origOverlap = calcOverlapArea(nodes);
    const int origOOB = grid.calcOutOfBoundsPenalty(nodes, ioCfg);
    const int origIO = calcIOLinePenalty(nodes, ioCfg, &nets, grid.width, grid.height);

    const std::string pylonType = selectPylonType(nodes, ioCfg);
    int pylonW = 2, pylonH = 2, pylonReach = getPylonReach();
    getPylonSpec(pylonType, pylonW, pylonH, pylonReach);

    std::vector<FacilityNode> candNodes = nodes;
    FixedOutlineGrid candGrid = grid;
    std::vector<RoutedNet> workingRoutes = routedNets ? *routedNets : std::vector<RoutedNet>{};
    RouterWorkspace workspace;

    bool pinnedEastPump = false;
    bool pinnedSouthPump = false;
    if (ioCfg && ioCfg->isWolong()) {
        for (const auto& n : candNodes) {
            if (!n.pinned || !isExternalFluidExtractorType(n.typeId)) continue;
            if (n.x == candGrid.width) pinnedEastPump = true;
            if (n.y == candGrid.height) pinnedSouthPump = true;
        }
    }

    int expansionRounds = 0;
    int added = 0;
    const bool origAllRouted = (routedNets != nullptr)
        ? areAllRoutesValid(*routedNets, nets.size())
        : false;

    while (added < poweredCount) {
        const auto uncovered = collectUncoveredPowered(candNodes, ioCfg, /*pinnedTargetsOnly=*/false);
        if (uncovered.empty()) break;

        PlacementCandidate chosen;
        std::vector<std::pair<int, int>> excluded;
        std::vector<RoutedNet> chosenRoutes;
        int bestUnrouted = std::numeric_limits<int>::max();

        for (int attempt = 0; attempt < kMaxRouteRetryCandidates; ++attempt) {
            PlacementCandidate cand = findBestPylonPlacement(
                candNodes, uncovered, candGrid.width, candGrid.height, pylonW, pylonH, pylonReach,
                ioCfg, workingRoutes.empty() ? nullptr : &workingRoutes,
                /*allowOverlap=*/false, /*forbidRoutedCells=*/false, &excluded);
            if (!cand.found) break;

            if (nets.empty() || cand.routePenalty == 0) {
                chosen = cand;
                bestUnrouted = 0;
                break;
            }

            // Probe routing to avoid breaking belts when an alternative 2x2 slot stays routable.
            candNodes.push_back(makePylonNode(nextAvailableNodeId(candNodes), pylonType, cand.x, cand.y));
            auto probeRoutes = Router::routeAll(
                candNodes, nets, candGrid.width, candGrid.height, routerOpts, nullptr, &workspace);
            candNodes.pop_back();

            const int unrouted = countUnrouted(probeRoutes, nets.size());
            if (unrouted == 0) {
                chosen = cand;
                bestUnrouted = 0;
                chosenRoutes = std::move(probeRoutes);
                break;
            }
            if (!chosen.found || unrouted < bestUnrouted) {
                chosen = cand;
                bestUnrouted = unrouted;
                chosenRoutes = std::move(probeRoutes);
            }
            excluded.emplace_back(cand.x, cand.y);
        }

        const bool needExpandForSpace = !chosen.found;
        const bool needExpandForRouting = origAllRouted && chosen.found && bestUnrouted > 0;
        if (allowGridExpand && (needExpandForSpace || needExpandForRouting) &&
            expansionRounds < kMaxGridExpansionRounds) {
            const bool canExpandW = !pinnedEastPump && (candGrid.width + 2 <= FixedOutlineGrid::MAX_DIMENSION);
            const bool canExpandH = !pinnedSouthPump && (candGrid.height + 2 <= FixedOutlineGrid::MAX_DIMENSION);
            if (canExpandW || canExpandH) {
                const int oldW = candGrid.width;
                const int oldH = candGrid.height;
                if (canExpandW && (!canExpandH || candGrid.width <= candGrid.height)) {
                    candGrid.width += 2;
                } else {
                    candGrid.height += 2;
                }
                redockExteriorPumpsOnExpand(candNodes, oldW, oldH, candGrid.width, candGrid.height, ioCfg);
                ++expansionRounds;
                continue;
            }
        }
        if (!chosen.found) break;

        candNodes.push_back(makePylonNode(nextAvailableNodeId(candNodes), pylonType, chosen.x, chosen.y));
        ++added;
        if (!chosenRoutes.empty()) {
            workingRoutes = std::move(chosenRoutes);
        } else if (!nets.empty()) {
            workingRoutes = Router::routeAll(
                candNodes, nets, candGrid.width, candGrid.height, routerOpts, nullptr, &workspace);
        }
    }

    if (added == 0) return 0;

    const int newPowerPenalty = calcPowerPenalty(candNodes, ioCfg);
    const int newOverlap = calcOverlapArea(candNodes);
    const int newOOB = candGrid.calcOutOfBoundsPenalty(candNodes, ioCfg);
    const int newIO = calcIOLinePenalty(candNodes, ioCfg, &nets, candGrid.width, candGrid.height);
    if (newPowerPenalty >= origPowerPenalty || newOverlap > origOverlap ||
        newOOB > origOOB || newIO > origIO) {
        return 0;
    }

    if (!nets.empty() && workingRoutes.size() != nets.size()) {
        workingRoutes = Router::routeAll(
            candNodes, nets, candGrid.width, candGrid.height, routerOpts, nullptr, &workspace);
    }

    nodes = std::move(candNodes);
    grid = candGrid;
    if (routedNets != nullptr) {
        *routedNets = std::move(workingRoutes);
    }

    DEBUG_LOG("PYLON", "Post-SA starvation repair added " << added << " pylon(s) (powerPenalty "
              << origPowerPenalty << " -> " << newPowerPenalty << ")");
    return added;
}

int pruneExcessPylons(std::vector<FacilityNode>& nodes,
                      const std::vector<LogicNet>& nets,
                      const FixedOutlineGrid& grid,
                      const IOLineConfig* ioCfg,
                      const RouterOptions& routerOpts,
                      std::vector<RoutedNet>* routedNets) {
    if (calcPowerPenalty(nodes, ioCfg) > 0) return 0;

    int origUnpinnedCount = 0;
    for (const auto& n : nodes) {
        if (!n.pinned && getNodePowerSupplyReach(n) > 0) {
            ++origUnpinnedCount;
        }
    }
    if (origUnpinnedCount == 0) return 0;

    const bool origAllRouted = (routedNets != nullptr)
        ? areAllRoutesValid(*routedNets, nets.size())
        : false;

    int removed = 0;

    // Phase 1: In-place removal of redundant unpinned pylons (frees 2x2 cells without moving anything).
    while (true) {
        int bestIdx = -1;
        int bestOuterScore = -1;
        int bestSumScore = -1;
        int bestId = -1;

        for (int i = 0; i < static_cast<int>(nodes.size()); ++i) {
            const auto& n = nodes[i];
            if (n.pinned || getNodePowerSupplyReach(n) <= 0) continue;

            std::vector<FacilityNode> probe;
            probe.reserve(nodes.size() - 1);
            for (int j = 0; j < static_cast<int>(nodes.size()); ++j) {
                if (j != i) probe.push_back(nodes[j]);
            }
            if (calcPowerPenalty(probe, ioCfg) != 0) continue;

            const int outerScore = std::max(n.x + n.getW(), n.y + n.getH());
            const int sumScore = n.x + n.y;
            if (outerScore > bestOuterScore ||
                (outerScore == bestOuterScore && sumScore > bestSumScore) ||
                (outerScore == bestOuterScore && sumScore == bestSumScore && n.id > bestId)) {
                bestIdx = i;
                bestOuterScore = outerScore;
                bestSumScore = sumScore;
                bestId = n.id;
            }
        }

        if (bestIdx < 0) break;
        nodes.erase(nodes.begin() + bestIdx);
        ++removed;
    }

    // Count remaining unpinned pylons and collect reusable IDs/types.
    std::vector<std::pair<int, std::string>> remainingUnpinnedMeta;
    for (const auto& n : nodes) {
        if (!n.pinned && getNodePowerSupplyReach(n) > 0) {
            remainingUnpinnedMeta.emplace_back(n.id, n.typeId);
        }
    }

    // Phase 2: If >= 2 unpinned pylons remain, try greedy 2x2 set-cover consolidation into strictly fewer.
    // (When remainingUnpinned == 1 and powered targets exist, 1 is already provably optimal.)
    const int remainingUnpinned = static_cast<int>(remainingUnpinnedMeta.size());
    if (remainingUnpinned >= 2) {
        std::vector<FacilityNode> baseNodes;
        baseNodes.reserve(nodes.size());
        for (const auto& n : nodes) {
            if (!n.pinned && getNodePowerSupplyReach(n) > 0) continue;
            baseNodes.push_back(n);
        }

        const std::string fallbackType = selectPylonType(nodes, ioCfg);
        const auto& gd = GameData::instance();
        const RegionMode region = ioCfg ? ioCfg->region : RegionMode::ValleyIV;
        RouterWorkspace workspace;

        auto tryConsolidate = [&](bool forbidRoutedCells) -> bool {
            std::vector<FacilityNode> candNodes = baseNodes;
            int placed = 0;

            while (placed < remainingUnpinned) {
                const auto uncovered = collectUncoveredPowered(candNodes, ioCfg, /*pinnedTargetsOnly=*/false);
                if (uncovered.empty()) break;
                if (placed + 1 >= remainingUnpinned) {
                    // Adding another pylon cannot achieve strictly fewer than remainingUnpinned.
                    return false;
                }

                const size_t slotIdx = static_cast<size_t>(placed);
                std::string pType = remainingUnpinnedMeta[slotIdx].second;
                if (!gd.isAllowedInRegion(pType, region)) {
                    pType = fallbackType;
                }
                int pw = 2, ph = 2, pReach = getPylonReach();
                getPylonSpec(pType, pw, ph, pReach);

                const PlacementCandidate cand = findBestPylonPlacement(
                    candNodes, uncovered, grid.width, grid.height, pw, ph, pReach,
                    ioCfg, routedNets, /*allowOverlap=*/false, forbidRoutedCells);
                if (!cand.found) return false;

                candNodes.push_back(makePylonNode(remainingUnpinnedMeta[slotIdx].first, pType, cand.x, cand.y));
                ++placed;
            }

            if (placed >= remainingUnpinned) return false;
            if (calcOverlapArea(candNodes) > 0) return false;
            if (grid.calcOutOfBoundsPenalty(candNodes, ioCfg) > 0) return false;
            if (calcPowerPenalty(candNodes, ioCfg) > 0) return false;
            if (calcIOLinePenalty(candNodes, ioCfg, &nets, grid.width, grid.height) > 0) return false;

            std::vector<RoutedNet> candRoutes;
            if (!nets.empty()) {
                candRoutes = Router::routeAll(
                    candNodes, nets, grid.width, grid.height, routerOpts, nullptr, &workspace);
                if (origAllRouted && !areAllRoutesValid(candRoutes, nets.size())) {
                    return false;
                }
            }

            removed += (remainingUnpinned - placed);
            nodes = std::move(candNodes);
            if (routedNets != nullptr && !nets.empty()) {
                *routedNets = std::move(candRoutes);
            }
            return true;
        };

        if (!tryConsolidate(/*forbidRoutedCells=*/false)) {
            (void)tryConsolidate(/*forbidRoutedCells=*/true);
        }
    }

    if (removed > 0) {
        DEBUG_LOG("PYLON", "Pruned " << removed << " excess pylon(s) (unpinned "
                  << origUnpinnedCount << " -> " << (origUnpinnedCount - removed) << ")");
    }
    return removed;
}

} // namespace PylonManager
