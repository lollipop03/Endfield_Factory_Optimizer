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
#include <cstdint>
#include <unordered_set>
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

/** @brief Returns true if a node is an external fluid/gas extractor governed by Wolong exterior water docking. */
[[nodiscard]] inline bool isExteriorWaterExtractor(const FacilityNode& node,
                                                   const IOLineConfig* ioCfg) noexcept {
    return ioCfg != nullptr && ioCfg->isWolong() && isExternalFluidExtractorType(node.typeId);
}

/** @brief Returns the Chebyshev expansion reach (in cells) around an Electric Pylon footprint. */
[[nodiscard]] inline int getPylonReach() noexcept {
    return static_cast<int>(PYLON_RANGE) - 1;
}

[[nodiscard]] inline int rectManhattanDistance(const FacilityNode& a, const FacilityNode& b) noexcept {
    const int dx = std::max(0, std::max(b.x - (a.x + a.getW()), a.x - (b.x + b.getW())));
    const int dy = std::max(0, std::max(b.y - (a.y + a.getH()), a.y - (b.y + b.getH())));
    return dx + dy;
}

[[nodiscard]] inline bool occupiesCell(const FacilityNode& node, int cx, int cy) noexcept {
    return cx >= node.x && cx < node.x + node.getW() &&
           cy >= node.y && cy < node.y + node.getH();
}

// ============================================================
// Spatial Bounds, Overlap, Power & Valley IV IO
// ============================================================

/** @brief Computes interior layout bounds, excluding exterior-docked Wolong fluid extractors. */
[[nodiscard]] LayoutBounds calcInteriorLayoutBounds(const std::vector<FacilityNode>& nodes,
                                                    const IOLineConfig* ioCfg);

/** @brief Calculates total pairwise AABB overlap area across all facility nodes. */
[[nodiscard]] int calcOverlapArea(const std::vector<FacilityNode>& nodes);

/** @brief Returns wireless power supply reach (in cells) for a facility node, or 0 if not a pylon. */
[[nodiscard]] int getNodePowerSupplyReach(const FacilityNode& node);

/** @brief Returns true if the facility footprint overlaps the pylon's electrical coverage field. */
[[nodiscard]] bool isNodePoweredByPylon(const FacilityNode& node, const FacilityNode& pylon);

[[nodiscard]] bool isLoaderPortFacingDir(const FacilityNode& node, int wantDx, int wantDy);
[[nodiscard]] int preferredLoaderRotationForDir(const FacilityNode& node, int wantDx, int wantDy);
[[nodiscard]] int preferredValleyRotation(const FacilityNode& node, bool isNorth);
[[nodiscard]] bool isValidNorthValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg);
[[nodiscard]] bool isValidWestValleyAttachment(const FacilityNode& node, const IOLineConfig& ioCfg);

// ============================================================
// Wolong Depot Bus & External Water Docking (WolongGeometry.cpp)
// ============================================================

/**
 * @brief Checks in-game Wuling orthogonal bus adjacency between two Depot Bus entities
 *        (non-overlapping, sharing at least 1 orthogonal edge cell).
 */
[[nodiscard]] bool areBusNodesConnected(const FacilityNode& parent,
                                        const FacilityNode& child,
                                        AttachmentSide* outSideOnParent = nullptr) noexcept;

/**
 * @brief Checks if a Depot Loader/Unloader is validly attached to an active Depot Bus node:
 *        its full long edge touches the bus AND its belt port faces outward away from the bus.
 * @param outSide Side of `loader` where `target` sits (Top/Bottom/Left/Right).
 */
[[nodiscard]] bool isLoaderAttachedToTarget(const FacilityNode& loader,
                                            const FacilityNode& target,
                                            AttachmentSide* outSide = nullptr);

/**
 * @brief Checks if a Depot Loader/Unloader is validly attached across one or more
 *        active Depot Bus nodes: every cell along its full long edge touches at least
 *        one non-overlapping target AND its belt port faces outward away from the bus.
 * @param outSide Side of `loader` where the bus sits (Top/Bottom/Left/Right).
 * @param outCoveringTargets Optional deduplicated list of covering bus node pointers.
 */
[[nodiscard]] bool isLoaderAttachedToBus(
    const FacilityNode& loader,
    const std::vector<const FacilityNode*>& validTargets,
    AttachmentSide* outSide = nullptr,
    std::vector<const FacilityNode*>* outCoveringTargets = nullptr);

/** @brief Collects outward-facing (x, y, rotation) candidates attaching a Loader/Unloader to any Depot Bus entity. */
[[nodiscard]] std::vector<PoseCandidate> collectWolongLoaderMoveCandidates(
    const FacilityNode& loader,
    const std::vector<FacilityNode>& nodes);

/** @brief Collects orthogonal edge-touching (x, y, rotation) candidates snapping a Depot Bus Section to existing bus nodes. */
[[nodiscard]] std::vector<PoseCandidate> collectWolongBusSectionMoveCandidates(
    const FacilityNode& section,
    const std::vector<FacilityNode>& nodes,
    int gridW,
    int gridH);

/**
 * @brief Collects guided (x, y, rotation) candidates for a Depot Bus Port touching
 *        existing Depot Bus Sections or aligned behind Depot Loaders/Unloaders.
 */
[[nodiscard]] std::vector<PoseCandidate> collectWolongBusPortMoveCandidates(
    const FacilityNode& port,
    const std::vector<FacilityNode>& nodes,
    int gridW,
    int gridH);

/**
 * @brief Collects the connected Wolong Depot Bus cluster rooted at `portIdx`:
 *        the Depot Bus Port, transitively connected Bus Sections, and attached Loaders/Unloaders.
 */
[[nodiscard]] std::vector<int> collectWolongBusCluster(
    int portIdx,
    const std::vector<FacilityNode>& nodes);

/**
 * @brief Runs multi-hop BFS from all Depot Bus Ports over orthogonal edge-touching Depot Bus Sections.
 *        Standalone Depot Bus Ports are valid; every Depot Bus Section must be transitively reachable from a Port.
 */
[[nodiscard]] WolongAttachmentAnalysis analyzeWolongAttachments(
    const std::vector<FacilityNode>& nodes,
    const IOLineConfig* ioCfg = nullptr);

[[nodiscard]] bool isPipeOutputFacingDir(const FacilityNode& node, int wantDx, int wantDy);
[[nodiscard]] int preferredWaterExtractorRotation(const FacilityNode& node, int waterSide);
[[nodiscard]] bool isValidExteriorWaterDock(const FacilityNode& node,
                                            int gridW,
                                            int gridH,
                                            const IOLineConfig& ioCfg,
                                            int* outSide = nullptr);

[[nodiscard]] std::vector<PoseCandidate> collectWolongWaterPumpMoveCandidates(
    const FacilityNode& pump,
    int gridW,
    int gridH,
    const IOLineConfig& ioCfg);

[[nodiscard]] int calcWaterEntryPenalty(const std::vector<FacilityNode>& nodes,
                                        int gridW,
                                        int gridH,
                                        const IOLineConfig* ioCfg);

[[nodiscard]] int calcWolongBusPenalty(const std::vector<FacilityNode>& nodes,
                                       const IOLineConfig* ioCfg);

// ============================================================
// Regional Facility Legality, Conduits, Power & Unified IO Penalty
// ============================================================

[[nodiscard]] int calcRegionFacilityPenalty(const std::vector<FacilityNode>& nodes,
                                            const IOLineConfig* ioCfg);

[[nodiscard]] int calcConduitPenalty(const std::vector<FacilityNode>& nodes,
                                     const std::vector<LogicNet>* nets,
                                     const IOLineConfig* ioCfg = nullptr);

[[nodiscard]] int calcPowerPenalty(const std::vector<FacilityNode>& nodes,
                                   const IOLineConfig* ioCfg = nullptr);

[[nodiscard]] int calcIOLinePenalty(const std::vector<FacilityNode>& nodes,
                                    const IOLineConfig* ioLineConfig,
                                    const std::vector<LogicNet>* nets = nullptr,
                                    int gridW = -1,
                                    int gridH = -1);

/**
 * @brief Per-node and per-net constraint violation diagnostics mirroring all optimizer penalties.
 */
struct LayoutDiagnostics {
    std::vector<int> overlappingNodeIds;
    std::vector<int> oobNodeIds;
    std::vector<int> unpoweredNodeIds;
    std::vector<int> illegalRegionNodeIds;
    std::vector<int> invalidValleyIONodeIds;
    std::vector<int> activeBusNodeIds;
    std::vector<int> invalidBusNodeIds;
    std::vector<int> invalidWaterNodeIds;
    std::vector<int> invalidConduitNetIndices;
};

/**
 * @brief Computes exact per-node and per-net constraint diagnostics (single source of truth for UI).
 */
[[nodiscard]] LayoutDiagnostics analyzeLayoutDiagnostics(
    const std::vector<FacilityNode>& nodes,
    int gridW,
    int gridH,
    const IOLineConfig* ioCfg,
    const std::vector<LogicNet>* nets = nullptr);

/**
 * @brief Returns true when a placement change newly makes any active net endpoint have zero
 *        building-free in-bounds exits for its transport layer (same predicate as routeSingleNet,
 *        ignoring route occupancy and direct-attachment/conduit nets).
 *
 * `candidateNodes` already contains the moved/rotated/swapped poses; `oldNodes` holds the
 * previous poses for the `changedCount` indices in `changedNodeIndices`.
 */
[[nodiscard]] bool placementExitGuardRejects(
    const std::vector<FacilityNode>& candidateNodes,
    const std::vector<LogicNet>& nets,
    const int* changedNodeIndices,
    const FacilityNode* oldNodes,
    int changedCount,
    int gridW,
    int gridH,
    bool enableDynamicPorts,
    bool skipBothEndpointsChanged = false);

/**
 * @brief Heuristic count of incident non-conduit nets on `nodeIdx` that retain at least one
 *        in-bounds, building-free exit cell (ignores direct-attach and item-lock rules).
 *        When `incidentNets` is non-null, only those net indices are scanned.
 */
[[nodiscard]] int countOpenPortExits(
    const std::vector<FacilityNode>& nodes,
    const std::vector<LogicNet>& nets,
    int nodeIdx,
    int gridW,
    int gridH,
    bool enableDynamicPorts,
    const std::vector<int>* incidentNets = nullptr);

} // namespace OptimizerGeometry
