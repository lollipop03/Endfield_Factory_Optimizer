#pragma once
#include "GameData.h"

/** @brief Represents a physical instance of a facility in the layout. */
struct FacilityNode {
    int id = -1;
    std::string typeId;       // facility type (e.g. "furnace")
    int baseW = 2, baseH = 2; // base grid size before rotation
    int x = 0, y = 0;         // grid position (top-left corner)
    int rotation = 0;         // 0, 90, 180, 270
    std::string recipeId;     // assigned recipe
    std::vector<int> connectedNodeIds;

private:
    mutable std::vector<Port> cachedWorldInputs;
    mutable std::vector<Port> cachedWorldOutputs;
    mutable bool inputsCacheValid = false;
    mutable bool outputsCacheValid = false;
    mutable int cachedX = -1, cachedY = -1, cachedRot = -1;

public:

    /** @return Current width based on rotation. */
    int getW() const { return (rotation == 90 || rotation == 270) ? baseH : baseW; }
    /** @return Current height based on rotation. */
    int getH() const { return (rotation == 90 || rotation == 270) ? baseW : baseH; }

    /** @brief Performs AABB overlap detection with another node. */
    bool overlaps(const FacilityNode& other) const {
        int ax1 = x, ay1 = y, ax2 = x + getW(), ay2 = y + getH();
        int bx1 = other.x, by1 = other.y, bx2 = other.x + other.getW(), by2 = other.y + other.getH();
        return (ax1 < bx2 && ax2 > bx1 && ay1 < by2 && ay2 > by1);
    }

    /** @return Area of overlap with another node. */
    int overlapArea(const FacilityNode& other) const {
        int ox = std::max(0, std::min(x + getW(), other.x + other.getW()) - std::max(x, other.x));
        int oy = std::max(0, std::min(y + getH(), other.y + other.getH()) - std::max(y, other.y));
        return ox * oy;
    }

    float centerX() const { return x + getW() / 2.0f; }
    float centerY() const { return y + getH() / 2.0f; }

    // --- I/O Ports ---
    /** @return Logical port positions before rotation. */
    std::vector<Port> getLocalInputs() const {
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

    std::vector<Port> getLocalOutputs() const {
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

    std::vector<Port> getWorldPorts(const std::vector<Port>& locals) const {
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
            res.push_back({x + rx, y + ry, rdx, rdy});
        }
        return res;
    }

    std::vector<Port> getWorldInputs() const {
        if (inputsCacheValid && cachedX == x && cachedY == y && cachedRot == rotation) {
            return cachedWorldInputs;
        }
        cachedWorldInputs = getWorldPorts(getLocalInputs());
        inputsCacheValid = true;
        cachedX = x;
        cachedY = y;
        cachedRot = rotation;
        return cachedWorldInputs;
    }

    std::vector<Port> getWorldOutputs() const {
        if (outputsCacheValid && cachedX == x && cachedY == y && cachedRot == rotation) {
            return cachedWorldOutputs;
        }
        cachedWorldOutputs = getWorldPorts(getLocalOutputs());
        outputsCacheValid = true;
        cachedX = x;
        cachedY = y;
        cachedRot = rotation;
        return cachedWorldOutputs;
    }

    void invalidatePortCache() {
        inputsCacheValid = false;
        outputsCacheValid = false;
    }
};
