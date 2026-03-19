#pragma once
#include "../Core/FacilityNode.h"
#include <vector>

/** @brief Defines the target bounding box for the factory layout. */
class FixedOutlineGrid {
public:
    int width = 30;
    int height = 30;

    FixedOutlineGrid() = default;
    FixedOutlineGrid(int w, int h) : width(w), height(h) {}

    /** @return Total distance of all nodes intruding beyond box bounds. */
    float calcOutOfBoundsPenalty(const std::vector<FacilityNode>& nodes) const {
        float penalty = 0.0f;
        for (const auto& n : nodes) {
            penalty += calcOutOfBoundsPenalty(n);
        }
        return penalty;
    }

    /** @return Distance of a single node intruding beyond box bounds. */
    float calcOutOfBoundsPenalty(const FacilityNode& n) const {
        float penalty = 0.0f;
        if (n.x < 0) penalty += (float)(-n.x);
        if (n.y < 0) penalty += (float)(-n.y);
        if (n.x + n.getW() > width) penalty += (float)(n.x + n.getW() - width);
        if (n.y + n.getH() > height) penalty += (float)(n.y + n.getH() - height);
        return penalty;
    }

    // Check if all nodes fit within the grid
    bool fitsAllNodes(const std::vector<FacilityNode>& nodes) const {
        for (const auto& n : nodes) {
            if (n.x < 0 || n.y < 0 || n.x + n.getW() > width || n.y + n.getH() > height)
                return false;
        }
        return true;
    }
};
