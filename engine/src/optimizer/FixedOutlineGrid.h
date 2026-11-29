/**
 * @file FixedOutlineGrid.h
 * @brief Target bounding-box grid dimensions and out-of-bounds penalty calculations.
 */
#pragma once
#include "core/FacilityNode.h"
#include "core/IOLineConfig.h"
#include <vector>
#include <algorithm>

/** 
 * @brief Defines the target bounding box for the factory layout.
 * 
 * Represents a fixed-size grid that constrains the placement of facility nodes.
 * The grid bounds are enforced through penalty calculations in the optimizer.
 */
class FixedOutlineGrid {
public:
    /// Minimum allowed grid dimension
    static constexpr int MIN_DIMENSION = 1;
    /// Default grid dimension
    static constexpr int DEFAULT_DIMENSION = 30;
    /// Maximum reasonable grid dimension (to prevent memory issues)
    static constexpr int MAX_DIMENSION = 1000;

    int width = DEFAULT_DIMENSION;
    int height = DEFAULT_DIMENSION;

    FixedOutlineGrid() = default;
    
    /**
     * @brief Constructs a grid with specified dimensions.
     * @param w Grid width (clamped to valid range)
     * @param h Grid height (clamped to valid range)
     */
    explicit FixedOutlineGrid(int w, int h) 
        : width(std::clamp(w, MIN_DIMENSION, MAX_DIMENSION))
        , height(std::clamp(h, MIN_DIMENSION, MAX_DIMENSION)) {}

    /**
     * @brief Calculates total out-of-bounds penalty for all interior nodes.
     *        In Wolong mode, external fluid extractors dock outside the grid boundary
     *        and are validated by OptimizerGeometry::calcWaterEntryPenalty instead.
     * @param nodes Vector of facility nodes to check
     * @param ioCfg Optional regional configuration
     * @return Sum of Manhattan distances interior nodes extend beyond grid bounds
     */
    [[nodiscard]] int calcOutOfBoundsPenalty(const std::vector<FacilityNode>& nodes,
                                             const IOLineConfig* ioCfg = nullptr) const {
        const bool isWolong = (ioCfg != nullptr && ioCfg->isWolong());
        int penalty = 0;
        for (const auto& n : nodes) {
            if (isWolong && isExternalFluidExtractorType(n.typeId)) continue;
            penalty += calcOutOfBoundsPenalty(n);
        }
        return penalty;
    }

    /**
     * @brief Calculates out-of-bounds penalty for a single node.
     * @param n Facility node to check
     * @return Manhattan distance the node extends beyond grid bounds (0 if fully inside)
     */
    [[nodiscard]] int calcOutOfBoundsPenalty(const FacilityNode& n) const {
        int penalty = 0;
        if (n.x < 0) penalty += (-n.x);
        if (n.y < 0) penalty += (-n.y);
        const int rightEdge = n.x + n.getW();
        const int bottomEdge = n.y + n.getH();
        if (rightEdge > width) penalty += (rightEdge - width);
        if (bottomEdge > height) penalty += (bottomEdge - height);
        return penalty;
    }

    /**
     * @brief Checks if all nodes fit completely within grid bounds.
     * @param nodes Vector of facility nodes to check
     * @return true if all nodes are fully contained within [0, width) x [0, height)
     */
    [[nodiscard]] bool fitsAllNodes(const std::vector<FacilityNode>& nodes) const {
        for (const auto& n : nodes) {
            if (n.x < 0 || n.y < 0 || 
                n.x + n.getW() > width || 
                n.y + n.getH() > height) {
                return false;
            }
        }
        return true;
    }
};
