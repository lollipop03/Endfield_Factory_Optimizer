#pragma once
#include <string>
#include <vector>
#include <unordered_map>

// ============================================================
// Static game data from Arknights: Endfield
// Translated from https://github.com/JamboChen/endfield-calc
// ============================================================

#include <nlohmann/json_fwd.hpp>

// ============================================================
// Static game data from Arknights: Endfield
// Federated via JSON files in data/ directory
// ============================================================

struct FacilityType {
    std::string id;
    std::string displayName;
    int powerConsumption = 0;
    int tier = 1;
    int gridW = 3;
    int gridH = 3;
};

struct RecipeItem {
    std::string itemId;
    int amount = 1;
};

struct Recipe {
    std::string id;
    std::vector<RecipeItem> inputs;
    std::vector<RecipeItem> outputs;
    std::string facilityTypeId;
    int craftingTime = 2;
};

struct ItemDef {
    std::string id;
    int tier = 1;
    bool isLiquid = false;
};

class GameData {
public:
    static GameData& instance();

    const std::vector<FacilityType>& getFacilityTypes() const { return facilityTypes_; }
    const std::vector<Recipe>& getRecipes() const { return recipes_; }
    const std::vector<ItemDef>& getItems() const { return items_; }

    const FacilityType* getFacilityType(const std::string& id) const;
    const Recipe* getRecipe(const std::string& id) const;
    std::vector<const Recipe*> getRecipesForFacility(const std::string& facilityTypeId) const;

private:
    GameData();
    void loadData();

    std::vector<FacilityType> facilityTypes_;
    std::vector<Recipe> recipes_;
    std::vector<ItemDef> items_;
    std::unordered_map<std::string, size_t> facilityTypeIndex_;
    std::unordered_map<std::string, size_t> recipeIndex_;
};
