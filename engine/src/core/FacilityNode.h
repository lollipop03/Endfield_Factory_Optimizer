/**
 * @file FacilityNode.h
 * @brief Physical facility placement model, AABB overlap helpers, and port projection.
 */
#pragma once
#include "core/GameData.h"
#include <algorithm>

/**
 * @brief Represents a physical instance of a facility in the factory layout.
 * 
 * A FacilityNode combines spatial information (position, size, rotation) with
 * logical information (type, recipe, connections). It supports rotation in
 * 90-degree increments and caches port positions for performance.
 */
struct FacilityNode {
    /// Unique identifier for this node instance
    int id = -1;
    
    /// Facility type identifier (e.g., "furnace", "assembler")
    std::string typeId;
    
    /// Base grid dimensions before rotation is applied
    int baseW = 2, baseH = 2;
    
    /// Grid position (top-left corner in grid coordinates)
    int x = 0, y = 0;
    
    /// Rotation in degrees (must be 0, 90, 180, or 270)
    int rotation = 0;
    
    /// Assigned recipe identifier for this facility
    std::string recipeId;
    
    /// IDs of other nodes connected to this one via logic nets
    std::vector<int> connectedNodeIds;

    /// Whether position and rotation are locked during SA/LP optimization
    bool pinned = false;

private:
    // Port position caching to avoid repeated rotation calculations
    mutable std::vector<Port> cachedWorldInputs;
    mutable std::vector<Port> cachedWorldOutputs;
    mutable bool inputsCacheValid = false;
    mutable bool outputsCacheValid = false;
    mutable int cachedInX = -1;
    mutable int cachedInY = -1;
    mutable int cachedInRot = -1;
    mutable int cachedOutX = -1;
    mutable int cachedOutY = -1;
    mutable int cachedOutRot = -1;

public:
    /**
     * @brief Gets effective width after applying rotation.
     * @return Width in grid cells (baseH if rotated 90/270°, baseW otherwise)
     */
    [[nodiscard]] int getW() const { 
        return (rotation == 90 || rotation == 270) ? baseH : baseW; 
    }
    
    /**
     * @brief Gets effective height after applying rotation.
     * @return Height in grid cells (baseW if rotated 90/270°, baseH otherwise)
     */
    [[nodiscard]] int getH() const { 
        return (rotation == 90 || rotation == 270) ? baseW : baseH; 
    }

    /**
     * @brief Performs axis-aligned bounding box (AABB) overlap detection.
     * @param other Another facility node to test against
     * @return true if this node's AABB overlaps with the other node's AABB
     */
    [[nodiscard]] bool overlaps(const FacilityNode& other) const {
        const int ax1 = x, ay1 = y, ax2 = x + getW(), ay2 = y + getH();
        const int bx1 = other.x, by1 = other.y;
        const int bx2 = other.x + other.getW(), by2 = other.y + other.getH();
        return (ax1 < bx2 && ax2 > bx1 && ay1 < by2 && ay2 > by1);
    }

    /**
     * @brief Calculates the area of overlap with another node.
     * @param other Another facility node
     * @return Overlap area in grid cells squared (0 if no overlap)
     */
    [[nodiscard]] int overlapArea(const FacilityNode& other) const {
        const int ox = std::max(0, std::min(x + getW(), other.x + other.getW()) - std::max(x, other.x));
        const int oy = std::max(0, std::min(y + getH(), other.y + other.getH()) - std::max(y, other.y));
        return ox * oy;
    }

    /** @brief Gets the X coordinate of the node's center point. */
    [[nodiscard]] float centerX() const { return x + getW() / 2.0f; }
    
    /** @brief Gets the Y coordinate of the node's center point. */
    [[nodiscard]] float centerY() const { return y + getH() / 2.0f; }

    /**
     * @brief Gets input port positions in local (pre-rotation) coordinates.
     * @return Vector of input ports, or fallback ports if facility type unknown
     */
    [[nodiscard]] std::vector<Port> getLocalInputs() const {
        const auto* ft = GameData::instance().getFacilityType(typeId);
        // If the facility type is known, always trust its port definition (even if empty)
        if (ft) return ft->inputPorts;

        // Fallback for completely unknown facility types
        std::vector<Port> res;
        if (baseH > baseW) {
            for (int y = 0; y < baseH; y++) res.push_back({0, y, -1, 0});
        } else {
            for (int x = 0; x < baseW; x++) res.push_back({x, 0, 0, -1});
        }
        return res;
    }

    /**
     * @brief Gets output port positions in local (pre-rotation) coordinates.
     * @return Vector of output ports, or fallback ports if facility type unknown
     */
    [[nodiscard]] std::vector<Port> getLocalOutputs() const {
        const auto* ft = GameData::instance().getFacilityType(typeId);
        // If the facility type is known, always trust its port definition (even if empty)
        if (ft) return ft->outputPorts;

        // Fallback for completely unknown facility types
        std::vector<Port> res;
        if (baseH > baseW) {
            for (int y = 0; y < baseH; y++) res.push_back({baseW - 1, y, 1, 0});
        } else {
            for (int x = 0; x < baseW; x++) res.push_back({x, baseH - 1, 0, 1});
        }
        return res;
    }

    /**
     * @brief Transforms local port coordinates to world coordinates with rotation.
     * @param locals Vector of ports in local (pre-rotation) coordinates
     * @return Vector of ports in world (post-rotation) coordinates
     */
    [[nodiscard]] std::vector<Port> getWorldPorts(const std::vector<Port>& locals) const {
        std::vector<Port> res;
        for (auto p : locals) {
            int lx = p.x, ly = p.y;
            int rx = lx, ry = ly;
            int rdx = p.dx, rdy = p.dy;
            if (rotation == 90) { 
                rx = baseH - 1 - ly; ry = lx; 
                rdx = -p.dy; rdy = p.dx;
            }
            else if (rotation == 180) { 
                rx = baseW - 1 - lx; ry = baseH - 1 - ly; 
                rdx = -p.dx; rdy = -p.dy;
            }
            else if (rotation == 270) { 
                rx = ly; ry = baseW - 1 - lx; 
                rdx = p.dy; rdy = -p.dx;
            }
            res.push_back({x + rx, y + ry, rdx, rdy, p.kind});
        }
        return res;
    }

    /**
     * @brief Gets input ports in world coordinates (with caching).
     * @return Const reference to cached input ports in world space
     */
    [[nodiscard]] const std::vector<Port>& getWorldInputs() const {
        if (inputsCacheValid && cachedInX == x && cachedInY == y && cachedInRot == rotation) {
            return cachedWorldInputs;
        }
        cachedWorldInputs = getWorldPorts(getLocalInputs());
        inputsCacheValid = true;
        cachedInX = x;
        cachedInY = y;
        cachedInRot = rotation;
        return cachedWorldInputs;
    }

    /**
     * @brief Gets output ports in world coordinates (with caching).
     * @return Const reference to cached output ports in world space
     */
    [[nodiscard]] const std::vector<Port>& getWorldOutputs() const {
        if (outputsCacheValid && cachedOutX == x && cachedOutY == y && cachedOutRot == rotation) {
            return cachedWorldOutputs;
        }
        cachedWorldOutputs = getWorldPorts(getLocalOutputs());
        outputsCacheValid = true;
        cachedOutX = x;
        cachedOutY = y;
        cachedOutRot = rotation;
        return cachedWorldOutputs;
    }

    /**
     * @brief Invalidates the port position cache.
     * 
     * Must be called after manually changing position, rotation, or base dimensions
     * to ensure getWorldInputs/getWorldOutputs return correct values.
     */
    void invalidatePortCache() noexcept {
        inputsCacheValid = false;
        outputsCacheValid = false;
    }
};
