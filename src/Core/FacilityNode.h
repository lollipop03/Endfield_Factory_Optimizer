#pragma once
#include <string>
#include <vector>

struct FacilityNode {
    int id = -1;
    std::string typeId;       // facility type (e.g. "furnace")
    int baseW = 2, baseH = 2; // base grid size before rotation
    int x = 0, y = 0;         // grid position (top-left corner)
    int rotation = 0;         // 0, 90, 180, 270
    std::string recipeId;     // assigned recipe
    std::vector<int> connectedNodeIds;

    // Effective width/height accounting for rotation
    int getW() const { return (rotation == 90 || rotation == 270) ? baseH : baseW; }
    int getH() const { return (rotation == 90 || rotation == 270) ? baseW : baseH; }

    // AABB overlap test
    bool overlaps(const FacilityNode& other) const {
        int ax1 = x, ay1 = y, ax2 = x + getW(), ay2 = y + getH();
        int bx1 = other.x, by1 = other.y, bx2 = other.x + other.getW(), by2 = other.y + other.getH();
        return (ax1 < bx2 && ax2 > bx1 && ay1 < by2 && ay2 > by1);
    }

    // Overlap area with another node
    int overlapArea(const FacilityNode& other) const {
        int ox = std::max(0, std::min(x + getW(), other.x + other.getW()) - std::max(x, other.x));
        int oy = std::max(0, std::min(y + getH(), other.y + other.getH()) - std::max(y, other.y));
        return ox * oy;
    }

    // Center coordinates (for wirelength calc)
    float centerX() const { return x + getW() / 2.0f; }
    float centerY() const { return y + getH() / 2.0f; }
};
