#pragma once
#include <string>
#include <vector>
#include <unordered_map>

// ============================================================
// Static game data from Arknights: Endfield
// Translated from https://github.com/JamboChen/endfield-calc
// ============================================================

#include <nlohmann/json_fwd.hpp>

/** @brief 2D coordinate on the layout grid, including outward normal direction. */
struct Port {
    int x, y;
    int dx, dy; // Direction normal pointing out of the building

    bool operator==(const Port& o) const {
        return x == o.x && y == o.y && dx == o.dx && dy == o.dy;
    }
};

static constexpr float PYLON_RANGE = 6.0f;
static constexpr const char* PYLON_ID = "ITEM_PORT_POWER_DIFFUSER_1";

/** @brief Metadata for a facility ingame. */
struct FacilityType {
    std::string id;
    std::string displayName;
    int powerConsumption = 0;
    int tier = 1;
    int gridW = 3;
    int gridH = 3;

    std::vector<Port> inputPorts;
    std::vector<Port> outputPorts;
};

/** @brief Logical item IO for a recipe. */
struct RecipeItem {
    std::string itemId;
    int amount = 1;
};

/** @brief Manufacturing formula mapping facility IDs to IOs. */
struct Recipe {
    std::string id;
    std::vector<RecipeItem> inputs;
    std::vector<RecipeItem> outputs;
    std::string facilityId;
    int craftingTime = 2;
};

/** @brief Definition of a material. */
struct ItemDef {
    std::string id;
    int tier = 1;
    bool isLiquid = false;
};

/** @brief Singleton manager for static game data. */
class GameData {
public:
    static GameData& instance();

    const std::vector<FacilityType>& getFacilityTypes() const { return facilityTypes_; }
    const std::vector<Recipe>& getRecipes() const { return recipes_; }
    const std::vector<ItemDef>& getItems() const { return items_; }

    const FacilityType* getFacilityType(const std::string& id) const;
    const Recipe* getRecipe(const std::string& id) const;
    /** @return All recipes compatible with the given facility ID. */
    std::vector<const Recipe*> getRecipesForFacility(const std::string& facilityId) const;

private:
    GameData();
    void loadData();

    std::vector<FacilityType> facilityTypes_;
    std::vector<Recipe> recipes_;
    std::vector<ItemDef> items_;
    std::unordered_map<std::string, size_t> facilityTypeIndex_;
    std::unordered_map<std::string, size_t> recipeIndex_;
};
