/**
 * @file WolongGeometry.cpp
 * @brief Wolong (Wuling) Depot Bus attachment BFS, move candidate generators, and exterior water docking geometry.
 */

#include "optimizer/ConstraintGeometry.h"
#include <algorithm>
#include <cstdlib>
#include <limits>
#include <queue>
#include <unordered_set>

namespace OptimizerGeometry {

bool areBusNodesConnected(const FacilityNode& parent,
                          const FacilityNode& child,
                          AttachmentSide* outSideOnParent) noexcept {
    if (parent.overlaps(child)) return false;

    const int ax1 = parent.x, ay1 = parent.y;
    const int ax2 = parent.x + parent.getW(), ay2 = parent.y + parent.getH();
    const int bx1 = child.x, by1 = child.y;
    const int bx2 = child.x + child.getW(), by2 = child.y + child.getH();

    const int horizOverlap = std::min(ax2, bx2) - std::max(ax1, bx1);
    const int vertOverlap = std::min(ay2, by2) - std::max(ay1, by1);

    if (by2 == ay1 && horizOverlap >= 1) {
        if (outSideOnParent) *outSideOnParent = AttachmentSide::Top;
        return true;
    }
    if (ay2 == by1 && horizOverlap >= 1) {
        if (outSideOnParent) *outSideOnParent = AttachmentSide::Bottom;
        return true;
    }
    if (bx2 == ax1 && vertOverlap >= 1) {
        if (outSideOnParent) *outSideOnParent = AttachmentSide::Left;
        return true;
    }
    if (ax2 == bx1 && vertOverlap >= 1) {
        if (outSideOnParent) *outSideOnParent = AttachmentSide::Right;
        return true;
    }
    return false;
}

bool isLoaderAttachedToTarget(const FacilityNode& loader,
                              const FacilityNode& target,
                              AttachmentSide* outSide) {
    if (loader.overlaps(target)) return false;

    const int w = loader.getW();
    const int h = loader.getH();
    const bool longHorizontal = w >= h;

    if (longHorizontal) {
        auto isEdgeCovered = [&](int y) {
            for (int x = loader.x; x < loader.x + w; ++x) {
                if (!occupiesCell(target, x, y)) return false;
            }
            return true;
        };
        if (isEdgeCovered(loader.y - 1) && isLoaderPortFacingDir(loader, 0, 1)) {
            if (outSide) *outSide = AttachmentSide::Top;
            return true;
        }
        if (isEdgeCovered(loader.y + h) && isLoaderPortFacingDir(loader, 0, -1)) {
            if (outSide) *outSide = AttachmentSide::Bottom;
            return true;
        }
        return false;
    }

    auto isEdgeCovered = [&](int x) {
        for (int y = loader.y; y < loader.y + h; ++y) {
            if (!occupiesCell(target, x, y)) return false;
        }
        return true;
    };
    if (isEdgeCovered(loader.x - 1) && isLoaderPortFacingDir(loader, 1, 0)) {
        if (outSide) *outSide = AttachmentSide::Left;
        return true;
    }
    if (isEdgeCovered(loader.x + w) && isLoaderPortFacingDir(loader, -1, 0)) {
        if (outSide) *outSide = AttachmentSide::Right;
        return true;
    }
    return false;
}

bool isLoaderAttachedToBus(
    const FacilityNode& loader,
    const std::vector<const FacilityNode*>& validTargets,
    AttachmentSide* outSide,
    std::vector<const FacilityNode*>* outCoveringTargets) {
    if (validTargets.empty()) return false;

    const int w = loader.getW();
    const int h = loader.getH();
    const bool longHorizontal = w >= h;

    auto pushUniqueTarget = [](std::vector<const FacilityNode*>& out, const FacilityNode* target) {
        if (std::find(out.begin(), out.end(), target) == out.end()) {
            out.push_back(target);
        }
    };

    auto checkHorizontalEdge = [&](int edgeY, std::vector<const FacilityNode*>& covering) {
        covering.clear();
        for (int x = loader.x; x < loader.x + w; ++x) {
            const FacilityNode* match = nullptr;
            for (const auto* target : validTargets) {
                if (target != nullptr && !loader.overlaps(*target) && occupiesCell(*target, x, edgeY)) {
                    match = target;
                    break;
                }
            }
            if (!match) return false;
            pushUniqueTarget(covering, match);
        }
        return true;
    };

    auto checkVerticalEdge = [&](int edgeX, std::vector<const FacilityNode*>& covering) {
        covering.clear();
        for (int y = loader.y; y < loader.y + h; ++y) {
            const FacilityNode* match = nullptr;
            for (const auto* target : validTargets) {
                if (target != nullptr && !loader.overlaps(*target) && occupiesCell(*target, edgeX, y)) {
                    match = target;
                    break;
                }
            }
            if (!match) return false;
            pushUniqueTarget(covering, match);
        }
        return true;
    };

    std::vector<const FacilityNode*> covering;
    if (longHorizontal) {
        if (isLoaderPortFacingDir(loader, 0, 1) && checkHorizontalEdge(loader.y - 1, covering)) {
            if (outSide) *outSide = AttachmentSide::Top;
            if (outCoveringTargets) *outCoveringTargets = std::move(covering);
            return true;
        }
        if (isLoaderPortFacingDir(loader, 0, -1) && checkHorizontalEdge(loader.y + h, covering)) {
            if (outSide) *outSide = AttachmentSide::Bottom;
            if (outCoveringTargets) *outCoveringTargets = std::move(covering);
            return true;
        }
        return false;
    }

    if (isLoaderPortFacingDir(loader, 1, 0) && checkVerticalEdge(loader.x - 1, covering)) {
        if (outSide) *outSide = AttachmentSide::Left;
        if (outCoveringTargets) *outCoveringTargets = std::move(covering);
        return true;
    }
    if (isLoaderPortFacingDir(loader, -1, 0) && checkVerticalEdge(loader.x + w, covering)) {
        if (outSide) *outSide = AttachmentSide::Right;
        if (outCoveringTargets) *outCoveringTargets = std::move(covering);
        return true;
    }
    return false;
}

std::vector<PoseCandidate> collectWolongLoaderMoveCandidates(
    const FacilityNode& loader,
    const std::vector<FacilityNode>& nodes) {
    std::vector<PoseCandidate> candidates;
    std::vector<const FacilityNode*> busTargets;
    busTargets.reserve(nodes.size());
    for (const auto& target : nodes) {
        if (isDepotBusType(target.typeId)) {
            busTargets.push_back(&target);
        }
    }
    if (busTargets.empty()) return candidates;

    std::unordered_set<int64_t> seen;
    seen.reserve(busTargets.size() * 24);

    const int rotNorth = preferredLoaderRotationForDir(loader, 0, -1); // bus below loader
    const int rotSouth = preferredLoaderRotationForDir(loader, 0, 1);  // bus above loader
    const int rotWest = preferredLoaderRotationForDir(loader, -1, 0);  // bus right of loader
    const int rotEast = preferredLoaderRotationForDir(loader, 1, 0);   // bus left of loader
    const int longSide = std::max(loader.baseW, loader.baseH);
    const int shortSide = std::min(loader.baseW, loader.baseH);

    auto rectsOverlap = [](int ax, int ay, int aw, int ah, const FacilityNode& b) {
        return ax < b.x + b.getW() && ax + aw > b.x &&
               ay < b.y + b.getH() && ay + ah > b.y;
    };

    auto isEdgeCoveredByBus = [&](int candX, int candY, int candW, int candH, int edgeCoord, bool horizontal) {
        for (const auto* b : busTargets) {
            if (rectsOverlap(candX, candY, candW, candH, *b)) return false;
        }
        if (horizontal) {
            for (int cx = candX; cx < candX + candW; ++cx) {
                bool covered = false;
                for (const auto* b : busTargets) {
                    if (occupiesCell(*b, cx, edgeCoord)) {
                        covered = true;
                        break;
                    }
                }
                if (!covered) return false;
            }
        } else {
            for (int cy = candY; cy < candY + candH; ++cy) {
                bool covered = false;
                for (const auto* b : busTargets) {
                    if (occupiesCell(*b, edgeCoord, cy)) {
                        covered = true;
                        break;
                    }
                }
                if (!covered) return false;
            }
        }
        return true;
    };

    auto addCandidate = [&](int x, int y, int rot) {
        const int64_t key = ((static_cast<int64_t>(x) & 0xFFFF) << 32) ^
                            ((static_cast<int64_t>(y) & 0xFFFF) << 16) ^
                            (static_cast<int64_t>(rot) & 0xFFFF);
        if (seen.insert(key).second) {
            candidates.push_back({x, y, rot});
        }
    };

    for (const auto* target : busTargets) {
        const int tw = target->getW();
        const int th = target->getH();

        // Top & Bottom of bus (horizontal loader, including positions spanning adjacent bus nodes)
        for (int x = target->x - longSide + 1; x <= target->x + tw - 1; ++x) {
            if (isEdgeCoveredByBus(x, target->y - shortSide, longSide, shortSide, target->y, true)) {
                addCandidate(x, target->y - shortSide, rotNorth);
            }
            if (isEdgeCoveredByBus(x, target->y + th, longSide, shortSide, target->y + th - 1, true)) {
                addCandidate(x, target->y + th, rotSouth);
            }
        }
        // Left & Right of bus (vertical loader, including positions spanning adjacent bus nodes)
        for (int y = target->y - longSide + 1; y <= target->y + th - 1; ++y) {
            if (isEdgeCoveredByBus(target->x - shortSide, y, shortSide, longSide, target->x, false)) {
                addCandidate(target->x - shortSide, y, rotWest);
            }
            if (isEdgeCoveredByBus(target->x + tw, y, shortSide, longSide, target->x + tw - 1, false)) {
                addCandidate(target->x + tw, y, rotEast);
            }
        }
    }
    return candidates;
}

std::vector<PoseCandidate> collectWolongBusSectionMoveCandidates(
    const FacilityNode& section,
    const std::vector<FacilityNode>& nodes,
    int gridW,
    int gridH) {
    std::vector<PoseCandidate> candidates;
    std::unordered_set<int64_t> seen;
    seen.reserve(nodes.size() * 32);

    auto addCandidate = [&](int x, int y, int w, int h, int rot) {
        if (gridW > 0 && (x < 0 || x + w > gridW)) return;
        if (gridH > 0 && (y < 0 || y + h > gridH)) return;
        const int64_t key = ((static_cast<int64_t>(x) & 0xFFFF) << 32) ^
                            ((static_cast<int64_t>(y) & 0xFFFF) << 16) ^
                            (static_cast<int64_t>(rot) & 0xFFFF);
        if (seen.insert(key).second) {
            candidates.push_back({x, y, rot});
        }
    };

    for (const auto& target : nodes) {
        if (target.id == section.id || !isDepotBusType(target.typeId)) continue;
        const int tw = target.getW();
        const int th = target.getH();
        for (int rot : {0, 90}) {
            const int sw = (rot == 90) ? section.baseH : section.baseW;
            const int sh = (rot == 90) ? section.baseW : section.baseH;
            // Top & Bottom of target (share >= 1 cell along X)
            for (int x = target.x - sw + 1; x <= target.x + tw - 1; ++x) {
                addCandidate(x, target.y - sh, sw, sh, rot);
                addCandidate(x, target.y + th, sw, sh, rot);
            }
            // Left & Right of target (share >= 1 cell along Y)
            for (int y = target.y - sh + 1; y <= target.y + th - 1; ++y) {
                addCandidate(target.x - sw, y, sw, sh, rot);
                addCandidate(target.x + tw, y, sw, sh, rot);
            }
        }
    }
    return candidates;
}

std::vector<PoseCandidate> collectWolongBusPortMoveCandidates(
    const FacilityNode& port,
    const std::vector<FacilityNode>& nodes,
    int gridW,
    int gridH) {
    std::vector<PoseCandidate> candidates;
    std::unordered_set<int64_t> seen;
    seen.reserve(nodes.size() * 24);

    const int rot = port.rotation;
    const int pw = port.getW();
    const int ph = port.getH();

    auto addCandidate = [&](int x, int y) {
        if (gridW > 0 && (x < 0 || x + pw > gridW)) return;
        if (gridH > 0 && (y < 0 || y + ph > gridH)) return;
        const int64_t key = ((static_cast<int64_t>(x) & 0xFFFF) << 32) ^
                            ((static_cast<int64_t>(y) & 0xFFFF) << 16) ^
                            (static_cast<int64_t>(rot) & 0xFFFF);
        if (seen.insert(key).second) {
            candidates.push_back({x, y, rot});
        }
    };

    for (const auto& target : nodes) {
        if (target.id == port.id) continue;
        if (isDepotBusType(target.typeId)) {
            const int tw = target.getW();
            const int th = target.getH();
            for (int x = target.x - pw + 1; x <= target.x + tw - 1; ++x) {
                addCandidate(x, target.y - ph);
                addCandidate(x, target.y + th);
            }
            for (int y = target.y - ph + 1; y <= target.y + th - 1; ++y) {
                addCandidate(target.x - pw, y);
                addCandidate(target.x + tw, y);
            }
        } else if (isLoaderOrUnloaderType(target.typeId)) {
            const int lw = target.getW();
            const int lh = target.getH();
            if (lw >= lh) {
                const int minX = std::min(target.x, target.x + lw - pw);
                const int maxX = std::max(target.x, target.x + lw - pw);
                if (isLoaderPortFacingDir(target, 0, 1)) {
                    for (int x = minX; x <= maxX; ++x) addCandidate(x, target.y - ph);
                } else if (isLoaderPortFacingDir(target, 0, -1)) {
                    for (int x = minX; x <= maxX; ++x) addCandidate(x, target.y + lh);
                }
            } else {
                const int minY = std::min(target.y, target.y + lh - ph);
                const int maxY = std::max(target.y, target.y + lh - ph);
                if (isLoaderPortFacingDir(target, 1, 0)) {
                    for (int y = minY; y <= maxY; ++y) addCandidate(target.x - pw, y);
                } else if (isLoaderPortFacingDir(target, -1, 0)) {
                    for (int y = minY; y <= maxY; ++y) addCandidate(target.x + lw, y);
                }
            }
        }
    }
    return candidates;
}

std::vector<int> collectWolongBusCluster(
    int portIdx,
    const std::vector<FacilityNode>& nodes) {
    std::vector<int> cluster;
    if (portIdx < 0 || portIdx >= static_cast<int>(nodes.size()) ||
        !isDepotBusPortType(nodes[portIdx].typeId)) {
        return cluster;
    }

    std::vector<uint8_t> visited(nodes.size(), 0);
    std::queue<int> bfs;
    std::vector<const FacilityNode*> clusterBusPtrs;

    visited[portIdx] = 1;
    bfs.push(portIdx);
    cluster.push_back(portIdx);
    clusterBusPtrs.push_back(&nodes[portIdx]);

    while (!bfs.empty()) {
        const int curIdx = bfs.front();
        bfs.pop();
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (visited[i] || !isDepotBusType(nodes[i].typeId)) continue;
            if (areBusNodesConnected(nodes[curIdx], nodes[i])) {
                visited[i] = 1;
                bfs.push(static_cast<int>(i));
                cluster.push_back(static_cast<int>(i));
                clusterBusPtrs.push_back(&nodes[i]);
            }
        }
    }

    for (size_t i = 0; i < nodes.size(); ++i) {
        if (visited[i] || !isLoaderOrUnloaderType(nodes[i].typeId)) continue;
        if (isLoaderAttachedToBus(nodes[i], clusterBusPtrs)) {
            visited[i] = 1;
            cluster.push_back(static_cast<int>(i));
        }
    }

    std::sort(cluster.begin(), cluster.end());
    return cluster;
}

WolongAttachmentAnalysis analyzeWolongAttachments(
    const std::vector<FacilityNode>& nodes,
    const IOLineConfig* ioCfg) {
    WolongAttachmentAnalysis analysis;
    std::vector<int> portIndices;
    std::vector<int> sectionIndices;
    portIndices.reserve(nodes.size());
    sectionIndices.reserve(nodes.size());

    for (size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        if (isDepotBusPortType(node.typeId)) {
            portIndices.push_back(static_cast<int>(i));
        } else if (isDepotBusSectionType(node.typeId)) {
            sectionIndices.push_back(static_cast<int>(i));
        }
    }

    analysis.portCount = static_cast<int>(portIndices.size());
    analysis.sectionCount = static_cast<int>(sectionIndices.size());
    analysis.hasBusEntities = !portIndices.empty() || !sectionIndices.empty();
    if (!analysis.hasBusEntities) return analysis;

    // Cap enforcement matching verified Wuling Core AIC limits (when configured > 0).
    if (ioCfg != nullptr) {
        if (ioCfg->maxBusPorts > 0 && analysis.portCount > ioCfg->maxBusPorts) {
            analysis.structuralPenalty +=
                (analysis.portCount - ioCfg->maxBusPorts) * kInvalidBusPortAttachmentPenalty;
        }
        if (ioCfg->maxBusSections > 0 && analysis.sectionCount > ioCfg->maxBusSections) {
            analysis.structuralPenalty +=
                (analysis.sectionCount - ioCfg->maxBusSections) * kInvalidBusSectionAttachmentPenalty;
        }
    }

    std::queue<int> bfs;
    std::vector<uint8_t> visited(nodes.size(), 0);
    std::vector<int> activeBusIndices;
    activeBusIndices.reserve(portIndices.size() + sectionIndices.size());

    for (int portIdx : portIndices) {
        visited[portIdx] = 1;
        analysis.validPortNodeIds.insert(nodes[portIdx].id);
        activeBusIndices.push_back(portIdx);
        bfs.push(portIdx);
    }

    while (!bfs.empty()) {
        const int curIdx = bfs.front();
        bfs.pop();
        for (int secIdx : sectionIndices) {
            if (visited[secIdx]) continue;
            AttachmentSide side = AttachmentSide::Top;
            if (areBusNodesConnected(nodes[curIdx], nodes[secIdx], &side)) {
                visited[secIdx] = 1;
                analysis.validSectionNodeIds.insert(nodes[secIdx].id);
                analysis.busTreeLinks.push_back({curIdx, secIdx, side});
                activeBusIndices.push_back(secIdx);
                bfs.push(secIdx);
            }
        }
    }

    for (int secIdx : sectionIndices) {
        if (visited[secIdx]) continue;
        int distPenalty = 0;
        if (!activeBusIndices.empty()) {
            int minDist = std::numeric_limits<int>::max();
            for (int actIdx : activeBusIndices) {
                minDist = std::min(minDist, rectManhattanDistance(nodes[secIdx], nodes[actIdx]));
            }
            distPenalty = minDist;
        }
        analysis.structuralPenalty += kInvalidBusSectionAttachmentPenalty + distPenalty;
    }

    return analysis;
}

bool isPipeOutputFacingDir(const FacilityNode& node, int wantDx, int wantDy) {
    const auto& outs = node.getWorldOutputs();
    bool sawPipe = false;
    for (const auto& p : outs) {
        if (p.kind != TransportKind::Pipe) continue;
        sawPipe = true;
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    return sawPipe;
}

int preferredWaterExtractorRotation(const FacilityNode& node, int waterSide) {
    int wantDx = 0, wantDy = 0;
    if (waterSide == IOLineConfig::WATER_N) { wantDx = 0; wantDy = 1; }
    else if (waterSide == IOLineConfig::WATER_E) { wantDx = -1; wantDy = 0; }
    else if (waterSide == IOLineConfig::WATER_S) { wantDx = 0; wantDy = -1; }
    else { wantDx = 1; wantDy = 0; }

    for (int rot : {0, 90, 180, 270}) {
        FacilityNode probe = node;
        probe.rotation = rot;
        probe.invalidatePortCache();
        if (isPipeOutputFacingDir(probe, wantDx, wantDy)) {
            return rot;
        }
    }
    return node.rotation;
}

bool isValidExteriorWaterDock(const FacilityNode& node,
                              int gridW,
                              int gridH,
                              const IOLineConfig& ioCfg,
                              int* outSide) {
    if (!ioCfg.isWolong() || !isExternalFluidExtractorType(node.typeId) || gridW <= 0 || gridH <= 0) {
        return false;
    }
    const int w = node.getW();
    const int h = node.getH();

    if (ioCfg.hasWaterSide(IOLineConfig::WATER_N) &&
        node.y == -h && node.x >= 0 && node.x + w <= gridW &&
        isPipeOutputFacingDir(node, 0, 1)) {
        if (outSide) *outSide = IOLineConfig::WATER_N;
        return true;
    }
    if (ioCfg.hasWaterSide(IOLineConfig::WATER_E) &&
        node.x == gridW && node.y >= 0 && node.y + h <= gridH &&
        isPipeOutputFacingDir(node, -1, 0)) {
        if (outSide) *outSide = IOLineConfig::WATER_E;
        return true;
    }
    if (ioCfg.hasWaterSide(IOLineConfig::WATER_S) &&
        node.y == gridH && node.x >= 0 && node.x + w <= gridW &&
        isPipeOutputFacingDir(node, 0, -1)) {
        if (outSide) *outSide = IOLineConfig::WATER_S;
        return true;
    }
    if (ioCfg.hasWaterSide(IOLineConfig::WATER_W) &&
        node.x == -w && node.y >= 0 && node.y + h <= gridH &&
        isPipeOutputFacingDir(node, 1, 0)) {
        if (outSide) *outSide = IOLineConfig::WATER_W;
        return true;
    }
    return false;
}

std::vector<PoseCandidate> collectWolongWaterPumpMoveCandidates(
    const FacilityNode& pump,
    int gridW,
    int gridH,
    const IOLineConfig& ioCfg) {
    std::vector<PoseCandidate> candidates;
    if (!ioCfg.isWolong() || gridW <= 0 || gridH <= 0) return candidates;

    for (int side : {IOLineConfig::WATER_N, IOLineConfig::WATER_E,
                     IOLineConfig::WATER_S, IOLineConfig::WATER_W}) {
        if (!ioCfg.hasWaterSide(side)) continue;
        const int rot = preferredWaterExtractorRotation(pump, side);
        const int w = (rot == 90 || rot == 270) ? pump.baseH : pump.baseW;
        const int h = (rot == 90 || rot == 270) ? pump.baseW : pump.baseH;
        if (side == IOLineConfig::WATER_N) {
            for (int x = 0; x <= gridW - w; ++x) candidates.push_back({x, -h, rot});
        } else if (side == IOLineConfig::WATER_E) {
            for (int y = 0; y <= gridH - h; ++y) candidates.push_back({gridW, y, rot});
        } else if (side == IOLineConfig::WATER_S) {
            for (int x = 0; x <= gridW - w; ++x) candidates.push_back({x, gridH, rot});
        } else {
            for (int y = 0; y <= gridH - h; ++y) candidates.push_back({-w, y, rot});
        }
    }
    return candidates;
}

int calcWaterEntryPenalty(const std::vector<FacilityNode>& nodes,
                          int gridW,
                          int gridH,
                          const IOLineConfig* ioCfg) {
    if (!ioCfg || !ioCfg->isWolong() || gridW <= 0 || gridH <= 0) return 0;

    int total = 0;
    const bool hasAnySide = ioCfg->hasAnyWaterSide();

    for (const auto& n : nodes) {
        if (!isExternalFluidExtractorType(n.typeId)) continue;
        if (!hasAnySide) {
            total += kMissingWaterEntrySidePenalty;
            continue;
        }
        if (isValidExteriorWaterDock(n, gridW, gridH, *ioCfg)) continue;

        const int w = n.getW();
        const int h = n.getH();
        int best = std::numeric_limits<int>::max();

        if (ioCfg->hasWaterSide(IOLineConfig::WATER_N)) {
            int p = std::abs(n.y - (-h));
            if (n.x < 0) p += -n.x;
            else if (n.x + w > gridW) p += (n.x + w - gridW);
            if (!isPipeOutputFacingDir(n, 0, 1)) p += kInvalidWaterDockOrientationPenalty;
            best = std::min(best, p);
        }
        if (ioCfg->hasWaterSide(IOLineConfig::WATER_E)) {
            int p = std::abs(n.x - gridW);
            if (n.y < 0) p += -n.y;
            else if (n.y + h > gridH) p += (n.y + h - gridH);
            if (!isPipeOutputFacingDir(n, -1, 0)) p += kInvalidWaterDockOrientationPenalty;
            best = std::min(best, p);
        }
        if (ioCfg->hasWaterSide(IOLineConfig::WATER_S)) {
            int p = std::abs(n.y - gridH);
            if (n.x < 0) p += -n.x;
            else if (n.x + w > gridW) p += (n.x + w - gridW);
            if (!isPipeOutputFacingDir(n, 0, -1)) p += kInvalidWaterDockOrientationPenalty;
            best = std::min(best, p);
        }
        if (ioCfg->hasWaterSide(IOLineConfig::WATER_W)) {
            int p = std::abs(n.x - (-w));
            if (n.y < 0) p += -n.y;
            else if (n.y + h > gridH) p += (n.y + h - gridH);
            if (!isPipeOutputFacingDir(n, 1, 0)) p += kInvalidWaterDockOrientationPenalty;
            best = std::min(best, p);
        }

        if (best != std::numeric_limits<int>::max()) {
            total += best;
        }
    }
    return total;
}

int calcWolongBusPenalty(const std::vector<FacilityNode>& nodes,
                         const IOLineConfig* ioCfg) {
    if (!ioCfg || !ioCfg->isWolong()) return 0;

    const auto wolong = analyzeWolongAttachments(nodes, ioCfg);
    int totalPenalty = wolong.structuralPenalty;

    std::vector<const FacilityNode*> validWolongTargets;
    validWolongTargets.reserve(nodes.size());
    for (const auto& target : nodes) {
        if (!isDepotBusType(target.typeId)) continue;
        if (isDepotBusPortType(target.typeId) && !wolong.validPortNodeIds.count(target.id)) continue;
        if (isDepotBusSectionType(target.typeId) && !wolong.validSectionNodeIds.count(target.id)) continue;
        validWolongTargets.push_back(&target);
    }

    for (const auto& n : nodes) {
        if (!isLoaderOrUnloaderType(n.typeId)) continue;
        if (validWolongTargets.empty()) {
            totalPenalty += kInvalidLoaderBusAttachmentPenalty;
            continue;
        }
        if (isLoaderAttachedToBus(n, validWolongTargets)) continue;
        int minDist = std::numeric_limits<int>::max();
        for (const auto* target : validWolongTargets) {
            minDist = std::min(minDist, rectManhattanDistance(n, *target));
        }
        totalPenalty += kInvalidLoaderBusAttachmentPenalty + minDist;
    }
    return totalPenalty;
}

} // namespace OptimizerGeometry
