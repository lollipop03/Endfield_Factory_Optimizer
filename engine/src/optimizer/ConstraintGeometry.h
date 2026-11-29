/**
 * @file ConstraintGeometry.h
 * @brief Shared spatial, power, Valley IV IO, and Wolong Depot Bus constraint geometry helpers.
 */
#pragma once

#include "core/FacilityNode.h"
#include "core/GameData.h"
#include "core/IOLineConfig.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

/**
 * @namespace OptimizerGeometry
 * @brief Single source of truth for spatial, power, Valley IV IO, and Wolong Bus
 *        constraint geometry shared between CompactorSA and CompactorLP.
 */
namespace OptimizerGeometry {

inline constexpr int kInvalidBusPortAttachmentPenalty = 15;
inline constexpr int kInvalidBusSectionAttachmentPenalty = 10;
inline constexpr int kInvalidLoaderBusAttachmentPenalty = 8;
inline constexpr int kInvalidValleyIOOrientationPenalty = 8;

struct LayoutBounds {
    int minX = 0;
    int minY = 0;
    int maxX = 0;
    int maxY = 0;
};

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
 * @brief Side of an anchor node where a covering neighbor sits flush.
 * - Top:    neighbor.y + neighbor.h == anchor.y, covering [anchor.x, anchor.x + anchor.w)
 * - Bottom: anchor.y + anchor.h == neighbor.y, covering [anchor.x, anchor.x + anchor.w)
 * - Left:   neighbor.x + neighbor.w == anchor.x, covering [anchor.y, anchor.y + anchor.h)
 * - Right:  anchor.x + anchor.w == neighbor.x, covering [anchor.y, anchor.y + anchor.h)
 */
enum class AttachmentSide {
    Top,
    Bottom,
    Left,
    Right
};

struct BusPortSectionLink {
    int portIdx = -1;
    int sectionIdx = -1;
    AttachmentSide side = AttachmentSide::Top;
};

struct WolongAttachmentAnalysis {
    bool hasBusEntities = false;
    int structuralPenalty = 0;
    std::unordered_set<int> validPortNodeIds;
    std::unordered_set<int> validSectionNodeIds;
    std::vector<BusPortSectionLink> portSectionLinks;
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

[[nodiscard]] inline int preferredValleyRotation(const FacilityNode& node, bool isNorth) {
    const int wantDx = isNorth ? 0 : 1;
    const int wantDy = isNorth ? 1 : 0;
    for (int rot : {0, 90, 180, 270}) {
        FacilityNode probe = node;
        probe.rotation = rot;
        probe.invalidatePortCache();
        const bool longAligned = isNorth ? (probe.getW() >= probe.getH()) : (probe.getH() >= probe.getW());
        if (longAligned && isLoaderPortFacingDir(probe, wantDx, wantDy)) {
            return rot;
        }
    }
    return node.rotation;
}

[[nodiscard]] inline bool isValidNorthValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg) {
    if (ioCfg.northLength() <= 0 || !isLoaderOrUnloaderType(node.typeId)) return false;
    const int longSide = std::max(node.baseW, node.baseH);
    const int maxX = ioCfg.northLength() - std::max(node.getW(), longSide);
    return node.y == 0 &&
           node.getW() >= node.getH() &&
           isLoaderPortFacingDir(node, 0, 1) &&
           node.x >= 0 &&
           node.x <= maxX;
}

[[nodiscard]] inline bool isValidWestValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg) {
    if (ioCfg.westLength() <= 0 || !isLoaderOrUnloaderType(node.typeId)) return false;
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

[[nodiscard]] inline std::vector<std::pair<int, int>> adjacentCellsForSide(const FacilityNode& node,
                                                                           AttachmentSide side) {
    std::vector<std::pair<int, int>> cells;
    if (side == AttachmentSide::Top || side == AttachmentSide::Bottom) {
        cells.reserve(node.getW());
        const int y = (side == AttachmentSide::Top) ? node.y - 1 : node.y + node.getH();
        for (int x = node.x; x < node.x + node.getW(); ++x) {
            cells.emplace_back(x, y);
        }
    } else {
        cells.reserve(node.getH());
        const int x = (side == AttachmentSide::Left) ? node.x - 1 : node.x + node.getW();
        for (int y = node.y; y < node.y + node.getH(); ++y) {
            cells.emplace_back(x, y);
        }
    }
    return cells;
}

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
        if (isEdgeCovered(loader.y - 1)) {
            if (outSide) *outSide = AttachmentSide::Top;
            return true;
        }
        if (isEdgeCovered(loader.y + h)) {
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
    if (isEdgeCovered(loader.x - 1)) {
        if (outSide) *outSide = AttachmentSide::Left;
        return true;
    }
    if (isEdgeCovered(loader.x + w)) {
        if (outSide) *outSide = AttachmentSide::Right;
        return true;
    }
    return false;
}

[[nodiscard]] inline std::vector<std::pair<int, int>> collectWolongLoaderMoveCandidates(
    const FacilityNode& loader,
    const std::vector<FacilityNode>& nodes) {
    std::vector<std::pair<int, int>> candidates;
    std::unordered_set<int64_t> seen;
    seen.reserve(nodes.size() * 8);

    auto addCandidate = [&](int x, int y) {
        const int64_t key = (static_cast<int64_t>(x) << 32) ^ static_cast<uint32_t>(y);
        if (seen.insert(key).second) {
            candidates.emplace_back(x, y);
        }
    };

    for (const auto& target : nodes) {
        if (!isDepotBusType(target.typeId)) continue;

        for (int candX = target.x - loader.getW(); candX <= target.x + target.getW(); ++candX) {
            for (int candY = target.y - loader.getH(); candY <= target.y + target.getH(); ++candY) {
                FacilityNode probe = loader;
                probe.x = candX;
                probe.y = candY;
                if (probe.overlaps(target)) continue;
                if (isLoaderAttachedToTarget(probe, target)) {
                    addCandidate(candX, candY);
                }
            }
        }
    }
    return candidates;
}

[[nodiscard]] inline WolongAttachmentAnalysis analyzeWolongAttachments(const std::vector<FacilityNode>& nodes) {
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

    analysis.hasBusEntities = !portIndices.empty() || !sectionIndices.empty();
    if (!analysis.hasBusEntities) return analysis;

    for (int portIdx : portIndices) {
        const auto& port = nodes[portIdx];
        bool portHasValidSide = false;

        for (AttachmentSide side : {AttachmentSide::Top, AttachmentSide::Bottom,
                                    AttachmentSide::Left, AttachmentSide::Right}) {
            const auto sideCells = adjacentCellsForSide(port, side);
            int coveringSection = -1;
            bool sideValid = true;

            for (const auto& cell : sideCells) {
                int matchedSection = -1;
                for (int secIdx : sectionIndices) {
                    if (!occupiesCell(nodes[secIdx], cell.first, cell.second)) continue;
                    if (matchedSection != -1) {
                        matchedSection = -2;
                        break;
                    }
                    matchedSection = secIdx;
                }

                if (matchedSection < 0) {
                    sideValid = false;
                    break;
                }
                if (coveringSection == -1) {
                    coveringSection = matchedSection;
                } else if (coveringSection != matchedSection) {
                    sideValid = false;
                    break;
                }
            }

            if (sideValid && coveringSection >= 0) {
                portHasValidSide = true;
                analysis.validSectionNodeIds.insert(nodes[coveringSection].id);
                analysis.portSectionLinks.push_back({portIdx, coveringSection, side});
            }
        }

        if (portHasValidSide) {
            analysis.validPortNodeIds.insert(port.id);
        } else {
            analysis.structuralPenalty += kInvalidBusPortAttachmentPenalty;
        }
    }

    for (int secIdx : sectionIndices) {
        const auto& section = nodes[secIdx];
        if (!analysis.validSectionNodeIds.count(section.id)) {
            analysis.structuralPenalty += kInvalidBusSectionAttachmentPenalty;
        }
    }

    return analysis;
}

[[nodiscard]] inline int calcPowerPenalty(const std::vector<FacilityNode>& nodes) {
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

[[nodiscard]] inline int calcIOLinePenalty(const std::vector<FacilityNode>& nodes,
                                           const IOLineConfig* ioLineConfig) {
    if (!ioLineConfig) return 0;

    int totalPenalty = 0;
    const bool hasValleyLines = (ioLineConfig->northLength() > 0 || ioLineConfig->westLength() > 0);
    const auto wolong = analyzeWolongAttachments(nodes);
    const bool hasWolongIO = wolong.hasBusEntities;
    if (!hasValleyLines && !hasWolongIO) return 0;

    totalPenalty += wolong.structuralPenalty;
    std::vector<const FacilityNode*> validWolongTargets;
    if (hasWolongIO) {
        validWolongTargets.reserve(nodes.size());
        for (const auto& target : nodes) {
            if (!isDepotBusType(target.typeId)) continue;
            if (isDepotBusPortType(target.typeId) && !wolong.validPortNodeIds.count(target.id)) continue;
            if (isDepotBusSectionType(target.typeId) && !wolong.validSectionNodeIds.count(target.id)) continue;
            validWolongTargets.push_back(&target);
        }
    }

    for (const auto& n : nodes) {
        if (!isLoaderOrUnloaderType(n.typeId)) continue;

        int minNodePenalty = std::numeric_limits<int>::max();

        if (hasValleyLines && ioLineConfig->northLength() > 0) {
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

        if (hasValleyLines && ioLineConfig->westLength() > 0) {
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

        if (hasWolongIO) {
            bool attachedToValidWolongTarget = false;
            for (const auto* target : validWolongTargets) {
                if (isLoaderAttachedToTarget(n, *target)) {
                    attachedToValidWolongTarget = true;
                    break;
                }
            }
            minNodePenalty = std::min(minNodePenalty,
                                      attachedToValidWolongTarget ? 0 : kInvalidLoaderBusAttachmentPenalty);
        }

        if (minNodePenalty != std::numeric_limits<int>::max()) {
            totalPenalty += minNodePenalty;
        }
    }
    return totalPenalty;
}

} // namespace OptimizerGeometry
