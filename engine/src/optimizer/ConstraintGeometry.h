/**
 * @file ConstraintGeometry.h
 * @brief Shared spatial, power, Valley IV IO, and Wolong (Depot Bus, External Water, Conduits) constraint geometry helpers.
 */
#pragma once

#include "core/FacilityNode.h"
#include "core/GameData.h"
#include "core/IOLineConfig.h"
#include "core/LogicNet.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

/**
 * @namespace OptimizerGeometry
 * @brief Single source of truth for spatial, power, Valley IV IO, and Wolong
 *        constraint geometry shared between CompactorSA and CompactorLP.
 */
namespace OptimizerGeometry {

inline constexpr int kIllegalRegionFacilityPenalty = 50;
inline constexpr int kInvalidBusPortAttachmentPenalty = 15;
inline constexpr int kInvalidBusSectionAttachmentPenalty = 10;
inline constexpr int kInvalidLoaderBusAttachmentPenalty = 8;
inline constexpr int kInvalidValleyIOOrientationPenalty = 8;
inline constexpr int kMissingWaterEntrySidePenalty = 25;
inline constexpr int kInvalidWaterDockOrientationPenalty = 8;
inline constexpr int kInvalidConduitLinkPenalty = 15;

struct LayoutBounds {
    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
};

struct PoseCandidate {
    int x = 0;
    int y = 0;
    int rotation = 0;
};

/** @brief Returns true if a node is an external fluid/gas extractor governed by Wolong exterior water docking. */
[[nodiscard]] inline bool isExteriorWaterExtractor(const FacilityNode& node,
                                                   const IOLineConfig* ioCfg) noexcept {
    return ioCfg != nullptr && ioCfg->isWolong() && isExternalFluidExtractorType(node.typeId);
}

/** @brief Computes the axis-aligned bounding box enclosing all facility nodes. */
[[nodiscard]] inline LayoutBounds calcLayoutBounds(const std::vector<FacilityNode>& nodes) {
    LayoutBounds bounds;
    if (nodes.empty()) return bounds;

    bounds.minX = nodes[0].x;
    bounds.minY = nodes[0].y;
    bounds.maxX = nodes[0].x + nodes[0].getW();
    bounds.maxY = nodes[0].y + nodes[0].getH();

    for (const auto& n : nodes) {
        bounds.minX = std::min(bounds.minX, n.x);
        bounds.minY = std::min(bounds.minY, n.y);
        bounds.maxX = std::max(bounds.maxX, n.x + n.getW());
        bounds.maxY = std::max(bounds.maxY, n.y + n.getH());
    }
    return bounds;
}

/** @brief Computes interior layout bounds, excluding exterior-docked Wolong fluid extractors. */
[[nodiscard]] inline LayoutBounds calcInteriorLayoutBounds(const std::vector<FacilityNode>& nodes,
                                                           const IOLineConfig* ioCfg) {
    LayoutBounds bounds;
    bool initialized = false;
    for (const auto& n : nodes) {
        if (isExteriorWaterExtractor(n, ioCfg)) continue;
        if (!initialized) {
            bounds.minX = n.x;
            bounds.minY = n.y;
            bounds.maxX = n.x + n.getW();
            bounds.maxY = n.y + n.getH();
            initialized = true;
        } else {
            bounds.minX = std::min(bounds.minX, n.x);
            bounds.minY = std::min(bounds.minY, n.y);
            bounds.maxX = std::max(bounds.maxX, n.x + n.getW());
            bounds.maxY = std::max(bounds.maxY, n.y + n.getH());
        }
    }
    return bounds;
}

/** @brief Calculates total pairwise AABB overlap area across all facility nodes. */
[[nodiscard]] inline int calcOverlapArea(const std::vector<FacilityNode>& nodes) {
    int total = 0;
    for (size_t i = 0; i < nodes.size(); ++i) {
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            total += nodes[i].overlapArea(nodes[j]);
        }
    }
    return total;
}

/**
 * @brief Side of an anchor node where a neighbor sits flush.
 * - Top:    neighbor.y + neighbor.h == anchor.y
 * - Bottom: anchor.y + anchor.h == neighbor.y
 * - Left:   neighbor.x + neighbor.w == anchor.x
 * - Right:  anchor.x + anchor.w == neighbor.x
 */
enum class AttachmentSide {
    Top,
    Bottom,
    Left,
    Right
};

struct BusTreeLink {
    int parentIdx = -1;
    int childIdx = -1;
    AttachmentSide side = AttachmentSide::Top; ///< Side of parent where child sits
};

struct WolongAttachmentAnalysis {
    bool hasBusEntities = false;
    int structuralPenalty = 0;
    int portCount = 0;
    int sectionCount = 0;
    std::unordered_set<int> validPortNodeIds;
    std::unordered_set<int> validSectionNodeIds;
    std::vector<BusTreeLink> busTreeLinks;
};

/** @brief Returns the Chebyshev expansion reach (in cells) around an Electric Pylon footprint. */
[[nodiscard]] inline int getPylonReach() noexcept {
    return static_cast<int>(PYLON_RANGE) - 1;
}

/** @brief Returns wireless power supply reach (in cells) for a facility node, or 0 if not a pylon. */
[[nodiscard]] inline int getNodePowerSupplyReach(const FacilityNode& node) {
    if (const auto* ft = GameData::instance().getFacilityType(node.typeId)) {
        if (ft->powerSupplyReach > 0) return ft->powerSupplyReach;
    }
    return isPowerPylonType(node.typeId) ? getPylonReach() : 0;
}

/** @brief Returns true if the facility footprint overlaps the pylon's electrical coverage field. */
[[nodiscard]] inline bool isNodePoweredByPylon(const FacilityNode& node, const FacilityNode& pylon) {
    const int reach = getNodePowerSupplyReach(pylon);
    if (reach <= 0) return false;
    FacilityNode rangeNode;
    rangeNode.x = pylon.x - reach;
    rangeNode.y = pylon.y - reach;
    rangeNode.baseW = pylon.getW() + 2 * reach;
    rangeNode.baseH = pylon.getH() + 2 * reach;
    rangeNode.rotation = 0;
    return node.overlapArea(rangeNode) > 0;
}

[[nodiscard]] inline int rectManhattanDistance(const FacilityNode& a, const FacilityNode& b) noexcept {
    const int dx = std::max(0, std::max(b.x - (a.x + a.getW()), a.x - (b.x + b.getW())));
    const int dy = std::max(0, std::max(b.y - (a.y + a.getH()), a.y - (b.y + b.getH())));
    return dx + dy;
}

[[nodiscard]] inline bool isLoaderPortFacingDir(const FacilityNode& node, int wantDx, int wantDy) {
    const auto& outs = node.getWorldOutputs();
    const auto& ins = node.getWorldInputs();
    if (outs.empty() && ins.empty()) return true;
    for (const auto& p : outs) {
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    for (const auto& p : ins) {
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    return true;
}

[[nodiscard]] inline int preferredLoaderRotationForDir(const FacilityNode& node, int wantDx, int wantDy) {
    const bool wantHorizontalLong = (wantDy != 0);
    for (int rot : {0, 90, 180, 270}) {
        FacilityNode probe = node;
        probe.rotation = rot;
        probe.invalidatePortCache();
        const bool longAligned = wantHorizontalLong ? (probe.getW() >= probe.getH()) : (probe.getH() >= probe.getW());
        if (longAligned && isLoaderPortFacingDir(probe, wantDx, wantDy)) {
            return rot;
        }
    }
    return node.rotation;
}

[[nodiscard]] inline int preferredValleyRotation(const FacilityNode& node, bool isNorth) {
    return preferredLoaderRotationForDir(node, isNorth ? 0 : 1, isNorth ? 1 : 0);
}

[[nodiscard]] inline bool isValidNorthValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg) {
    if (ioCfg.isWolong() || ioCfg.northLength() <= 0 || !isLoaderOrUnloaderType(node.typeId)) return false;
    const int longSide = std::max(node.baseW, node.baseH);
    const int maxX = ioCfg.northLength() - std::max(node.getW(), longSide);
    return node.y == 0 &&
           node.getW() >= node.getH() &&
           isLoaderPortFacingDir(node, 0, 1) &&
           node.x >= 0 &&
           node.x <= maxX;
}

[[nodiscard]] inline bool isValidWestValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg) {
    if (ioCfg.isWolong() || ioCfg.westLength() <= 0 || !isLoaderOrUnloaderType(node.typeId)) return false;
    const int longSide = std::max(node.baseW, node.baseH);
    const int maxY = ioCfg.westLength() - std::max(node.getH(), longSide);
    return node.x == 0 &&
           node.getH() >= node.getW() &&
           isLoaderPortFacingDir(node, 1, 0) &&
           node.y >= 0 &&
           node.y <= maxY;
}

[[nodiscard]] inline bool occupiesCell(const FacilityNode& node, int cx, int cy) noexcept {
    return cx >= node.x && cx < node.x + node.getW() &&
           cy >= node.y && cy < node.y + node.getH();
}

/**
 * @brief Checks in-game Wuling orthogonal bus adjacency between two Depot Bus entities
 *        (non-overlapping, sharing at least 1 orthogonal edge cell).
 */
[[nodiscard]] inline bool areBusNodesConnected(const FacilityNode& parent,
                                               const FacilityNode& child,
                                               AttachmentSide* outSideOnParent = nullptr) noexcept {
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

/**
 * @brief Checks if a Depot Loader/Unloader is validly attached to an active Depot Bus node:
 *        its full long edge touches the bus AND its belt port faces outward away from the bus.
 * @param outSide Side of `loader` where `target` sits (Top/Bottom/Left/Right).
 */
[[nodiscard]] inline bool isLoaderAttachedToTarget(const FacilityNode& loader,
                                                   const FacilityNode& target,
                                                   AttachmentSide* outSide = nullptr) {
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

/** @brief Collects outward-facing (x, y, rotation) candidates attaching a Loader/Unloader to any Depot Bus entity. */
[[nodiscard]] inline std::vector<PoseCandidate> collectWolongLoaderMoveCandidates(
    const FacilityNode& loader,
    const std::vector<FacilityNode>& nodes) {
    std::vector<PoseCandidate> candidates;
    std::unordered_set<int64_t> seen;
    seen.reserve(nodes.size() * 16);

    const int rotNorth = preferredLoaderRotationForDir(loader, 0, -1); // bus below loader
    const int rotSouth = preferredLoaderRotationForDir(loader, 0, 1);  // bus above loader
    const int rotWest = preferredLoaderRotationForDir(loader, -1, 0);  // bus right of loader
    const int rotEast = preferredLoaderRotationForDir(loader, 1, 0);   // bus left of loader
    const int longSide = std::max(loader.baseW, loader.baseH);
    const int shortSide = std::min(loader.baseW, loader.baseH);

    auto addCandidate = [&](int x, int y, int rot) {
        const int64_t key = ((static_cast<int64_t>(x) & 0xFFFF) << 32) ^
                            ((static_cast<int64_t>(y) & 0xFFFF) << 16) ^
                            (static_cast<int64_t>(rot) & 0xFFFF);
        if (seen.insert(key).second) {
            candidates.push_back({x, y, rot});
        }
    };

    for (const auto& target : nodes) {
        if (!isDepotBusType(target.typeId)) continue;
        const int tw = target.getW();
        const int th = target.getH();

        // Top & Bottom of bus (horizontal loader)
        for (int x = target.x; x <= target.x + tw - longSide; ++x) {
            addCandidate(x, target.y - shortSide, rotNorth);
            addCandidate(x, target.y + th, rotSouth);
        }
        // Left & Right of bus (vertical loader)
        for (int y = target.y; y <= target.y + th - longSide; ++y) {
            addCandidate(target.x - shortSide, y, rotWest);
            addCandidate(target.x + tw, y, rotEast);
        }
    }
    return candidates;
}

/** @brief Collects orthogonal edge-touching (x, y, rotation) candidates snapping a Depot Bus Section to existing bus nodes. */
[[nodiscard]] inline std::vector<PoseCandidate> collectWolongBusSectionMoveCandidates(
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

/**
 * @brief Runs multi-hop BFS from all Depot Bus Ports over orthogonal edge-touching Depot Bus Sections.
 *        Standalone Depot Bus Ports are valid; every Depot Bus Section must be transitively reachable from a Port.
 */
[[nodiscard]] inline WolongAttachmentAnalysis analyzeWolongAttachments(
    const std::vector<FacilityNode>& nodes,
    const IOLineConfig* ioCfg = nullptr) {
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

// ============================================================
// Wolong External Water / Fluid Entry (Exterior Boundary Dock)
// ============================================================

[[nodiscard]] inline bool isPipeOutputFacingDir(const FacilityNode& node, int wantDx, int wantDy) {
    const auto& outs = node.getWorldOutputs();
    bool sawPipe = false;
    for (const auto& p : outs) {
        if (p.kind != TransportKind::Pipe) continue;
        sawPipe = true;
        if (p.dx != wantDx || p.dy != wantDy) return false;
    }
    return sawPipe;
}

[[nodiscard]] inline int preferredWaterExtractorRotation(const FacilityNode& node, int waterSide) {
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

[[nodiscard]] inline bool isValidExteriorWaterDock(const FacilityNode& node,
                                                   int gridW,
                                                   int gridH,
                                                   const IOLineConfig& ioCfg,
                                                   int* outSide = nullptr) {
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

[[nodiscard]] inline std::vector<PoseCandidate> collectWolongWaterPumpMoveCandidates(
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

[[nodiscard]] inline int calcWaterEntryPenalty(const std::vector<FacilityNode>& nodes,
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

// ============================================================
// Regional Facility Legality & Underground Conduit Constraints
// ============================================================

[[nodiscard]] inline int calcRegionFacilityPenalty(const std::vector<FacilityNode>& nodes,
                                                   const IOLineConfig* ioCfg) {
    if (!ioCfg || ioCfg->isWolong()) return 0;
    const auto& gd = GameData::instance();
    int total = 0;
    for (const auto& n : nodes) {
        if (!gd.isAllowedInRegion(n.typeId, ioCfg->region)) {
            total += kIllegalRegionFacilityPenalty;
        }
    }
    return total;
}

[[nodiscard]] inline int calcConduitPenalty(const std::vector<FacilityNode>& nodes,
                                            const std::vector<LogicNet>* nets,
                                            const IOLineConfig* ioCfg = nullptr) {
    if (!nets || nets->empty()) return 0;

    bool hasConduitNet = false;
    for (const auto& net : *nets) {
        if (net.transport == TransportKind::UndergroundConduit) {
            hasConduitNet = true;
            break;
        }
    }
    if (!hasConduitNet) return 0;

    std::unordered_map<int, const FacilityNode*> nodeById;
    nodeById.reserve(nodes.size() * 2 + 1);
    for (const auto& n : nodes) nodeById[n.id] = &n;

    std::unordered_map<int, int> inletOutDeg;
    std::unordered_map<int, int> outletInDeg;
    for (const auto& net : *nets) {
        if (net.transport != TransportKind::UndergroundConduit) continue;
        inletOutDeg[net.srcId]++;
        outletInDeg[net.dstId]++;
    }

    int total = 0;
    for (const auto& net : *nets) {
        if (net.transport != TransportKind::UndergroundConduit) continue;
        if (ioCfg && !ioCfg->isWolong()) {
            total += kInvalidConduitLinkPenalty;
            continue;
        }
        auto itSrc = nodeById.find(net.srcId);
        auto itDst = nodeById.find(net.dstId);
        if (itSrc == nodeById.end() || itDst == nodeById.end()) {
            total += kInvalidConduitLinkPenalty;
            continue;
        }
        const FacilityNode& src = *itSrc->second;
        const FacilityNode& dst = *itDst->second;
        if (!canPairConduits(src.typeId, dst.typeId)) {
            total += kInvalidConduitLinkPenalty;
            continue;
        }
        if (inletOutDeg[net.srcId] > 1 || outletInDeg[net.dstId] > 1) {
            total += kInvalidConduitLinkPenalty;
        }
        const double dist = std::hypot(static_cast<double>(src.centerX() - dst.centerX()),
                                       static_cast<double>(src.centerY() - dst.centerY()));
        if (dist > static_cast<double>(UDPIPE_MAX_DISTANCE) + 1e-6) {
            total += kInvalidConduitLinkPenalty +
                     static_cast<int>(std::ceil(dist - static_cast<double>(UDPIPE_MAX_DISTANCE)));
        }
    }
    return total;
}

// ============================================================
// Power & Unified Regional IO Penalty
// ============================================================

[[nodiscard]] inline int calcPowerPenalty(const std::vector<FacilityNode>& nodes,
                                          const IOLineConfig* ioCfg = nullptr) {
    auto floorDiv = [](int value, int divisor) {
        if (value >= 0) return value / divisor;
        return -(((-value) + divisor - 1) / divisor);
    };

    constexpr int kCellSize = 12;
    int violations = 0;
    std::unordered_map<uint64_t, std::vector<const FacilityNode*>> pylonBuckets;
    auto key = [](int bx, int by) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(by));
    };

    int maxReach = getPylonReach();
    for (const auto& n : nodes) {
        const int reach = getNodePowerSupplyReach(n);
        if (reach <= 0) continue;
        maxReach = std::max(maxReach, reach);
        const int cx = n.x + n.getW() / 2;
        const int cy = n.y + n.getH() / 2;
        pylonBuckets[key(floorDiv(cx, kCellSize), floorDiv(cy, kCellSize))].push_back(&n);
    }

    const int queryExpand = maxReach + 1;
    for (const auto& n : nodes) {
        if (getNodePowerSupplyReach(n) > 0) continue;
        // Exterior-docked Wolong Fluid Pumps are powered outside the Core AIC grid.
        if (isExteriorWaterExtractor(n, ioCfg)) continue;
        const auto* ft = GameData::instance().getFacilityType(n.typeId);
        if (!ft || ft->powerConsumption <= 0) continue;

        bool powered = false;
        const int queryMinX = floorDiv(n.x - queryExpand, kCellSize);
        const int queryMaxX = floorDiv(n.x + n.getW() + queryExpand, kCellSize);
        const int queryMinY = floorDiv(n.y - queryExpand, kCellSize);
        const int queryMaxY = floorDiv(n.y + n.getH() + queryExpand, kCellSize);

        for (int by = queryMinY; by <= queryMaxY && !powered; ++by) {
            for (int bx = queryMinX; bx <= queryMaxX && !powered; ++bx) {
                auto it = pylonBuckets.find(key(bx, by));
                if (it == pylonBuckets.end()) continue;
                for (const auto* p : it->second) {
                    if (isNodePoweredByPylon(n, *p)) {
                        powered = true;
                        break;
                    }
                }
            }
        }

        if (!powered) violations += 1;
    }
    return violations;
}

[[nodiscard]] inline int calcWolongBusPenalty(const std::vector<FacilityNode>& nodes,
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
        bool attached = false;
        int minDist = std::numeric_limits<int>::max();
        for (const auto* target : validWolongTargets) {
            if (isLoaderAttachedToTarget(n, *target)) {
                attached = true;
                break;
            }
            minDist = std::min(minDist, rectManhattanDistance(n, *target));
        }
        if (!attached) {
            totalPenalty += kInvalidLoaderBusAttachmentPenalty + minDist;
        }
    }
    return totalPenalty;
}

[[nodiscard]] inline int calcIOLinePenalty(const std::vector<FacilityNode>& nodes,
                                           const IOLineConfig* ioLineConfig,
                                           const std::vector<LogicNet>* nets = nullptr,
                                           int gridW = -1,
                                           int gridH = -1) {
    if (!ioLineConfig) return 0;

    int totalPenalty = calcRegionFacilityPenalty(nodes, ioLineConfig);
    totalPenalty += calcConduitPenalty(nodes, nets, ioLineConfig);

    if (ioLineConfig->isWolong()) {
        totalPenalty += calcWolongBusPenalty(nodes, ioLineConfig);
        totalPenalty += calcWaterEntryPenalty(nodes, gridW, gridH, ioLineConfig);
        return totalPenalty;
    }

    // Valley IV mode: perimeter N/W IO lines only.
    const bool hasValleyLines = (ioLineConfig->northLength() > 0 || ioLineConfig->westLength() > 0);
    if (!hasValleyLines) return totalPenalty;

    for (const auto& n : nodes) {
        if (!isLoaderOrUnloaderType(n.typeId)) continue;

        int minNodePenalty = std::numeric_limits<int>::max();

        if (ioLineConfig->northLength() > 0) {
            int p = std::abs(n.y);
            const int longSide = std::max(n.baseW, n.baseH);
            if (n.getW() < n.getH() || !isLoaderPortFacingDir(n, 0, 1)) {
                p += kInvalidValleyIOOrientationPenalty;
            }
            const int maxX = ioLineConfig->northLength() - std::max(n.getW(), longSide);
            if (n.x < 0) p += -n.x;
            else if (n.x > maxX) p += (n.x - maxX);
            minNodePenalty = std::min(minNodePenalty, p);
        }

        if (ioLineConfig->westLength() > 0) {
            int p = std::abs(n.x);
            const int longSide = std::max(n.baseW, n.baseH);
            if (n.getH() < n.getW() || !isLoaderPortFacingDir(n, 1, 0)) {
                p += kInvalidValleyIOOrientationPenalty;
            }
            const int maxY = ioLineConfig->westLength() - std::max(n.getH(), longSide);
            if (n.y < 0) p += -n.y;
            else if (n.y > maxY) p += (n.y - maxY);
            minNodePenalty = std::min(minNodePenalty, p);
        }

        if (minNodePenalty != std::numeric_limits<int>::max()) {
            totalPenalty += minNodePenalty;
        }
    }
    return totalPenalty;
}

} // namespace OptimizerGeometry
