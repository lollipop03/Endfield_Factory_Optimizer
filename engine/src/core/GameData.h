/**
 * @file GameData.h
 * @brief Static game catalog definitions (facilities, recipes, items) and singleton loader.
 */
#pragma once
#include <string>
#include <vector>
#include <unordered_map>

// ============================================================
// Static game data from Arknights: Endfield
// Translated from https://github.com/JamboChen/endfield-calc
// ============================================================

#include <nlohmann/json_fwd.hpp>

/**
 * @brief 2D coordinate on the layout grid with directional normal.
 * 
 * Represents a port location and its outward-facing direction for
 * conveyor/pipe connections.
 */
struct Port {
    int x, y;    ///< Port position in grid coordinates
    int dx, dy;  ///< Direction normal pointing out of the building

    bool operator==(const Port& o) const {
        return x == o.x && y == o.y && dx == o.dx && dy == o.dy;
    }
};

/// Maximum distance a power pylon can supply electricity
static constexpr float PYLON_RANGE = 6.0f;
/// Identifier for power pylon facility type
static constexpr const char* PYLON_ID = "ITEM_PORT_POWER_DIFFUSER_1";

/// Logistics module IDs
static constexpr const char* LOG_BRIDGE_ID = "ITEM_LOG_CONNECTOR";
static constexpr const char* LOG_CONVERGER_ID = "ITEM_LOG_CONVERGER";
static constexpr const char* LOG_SPLITTER_ID = "ITEM_LOG_SPLITTER";

/// IO facility IDs
static constexpr const char* LOADER_ID = "ITEM_PORT_LOADER_1";
static constexpr const char* UNLOADER_ID = "ITEM_PORT_UNLOADER_1";
static constexpr const char* DEPOT_BUS_PORT_ID = "ITEM_PORT_LOG_HONGS_BUS_SOURCE";
static constexpr const char* DEPOT_BUS_SECTION_ID = "ITEM_PORT_LOG_HONGS_BUS";

[[nodiscard]] inline bool isConvergerType(const std::string& typeId) {
    return typeId == LOG_CONVERGER_ID;
}

[[nodiscard]] inline bool isSplitterType(const std::string& typeId) {
    return typeId == LOG_SPLITTER_ID;
}

[[nodiscard]] inline bool isBridgeType(const std::string& typeId) {
    return typeId == LOG_BRIDGE_ID;
}

[[nodiscard]] inline bool isLogisticsType(const std::string& typeId) {
    return isConvergerType(typeId) || isSplitterType(typeId) || isBridgeType(typeId);
}

[[nodiscard]] inline bool isLogisticsJunctionType(const std::string& typeId) {
    return isConvergerType(typeId) || isSplitterType(typeId);
}

[[nodiscard]] inline bool isLoaderOrUnloaderType(const std::string& typeId) {
    return typeId == LOADER_ID || typeId == UNLOADER_ID;
}

[[nodiscard]] inline bool isDepotBusPortType(const std::string& typeId) {
    return typeId == DEPOT_BUS_PORT_ID;
}

[[nodiscard]] inline bool isDepotBusSectionType(const std::string& typeId) {
    return typeId == DEPOT_BUS_SECTION_ID;
}

[[nodiscard]] inline bool isDepotBusType(const std::string& typeId) {
    return isDepotBusPortType(typeId) || isDepotBusSectionType(typeId);
}

[[nodiscard]] inline bool allowsDirectIOAttachment(const std::string& aTypeId, const std::string& bTypeId) {
    if ((isLoaderOrUnloaderType(aTypeId) && isLogisticsJunctionType(bTypeId)) ||
        (isLoaderOrUnloaderType(bTypeId) && isLogisticsJunctionType(aTypeId))) {
        return true;
    }
    if ((isLoaderOrUnloaderType(aTypeId) && isDepotBusType(bTypeId)) ||
        (isLoaderOrUnloaderType(bTypeId) && isDepotBusType(aTypeId))) {
        return true;
    }
    return (isDepotBusPortType(aTypeId) && isDepotBusSectionType(bTypeId)) ||
           (isDepotBusPortType(bTypeId) && isDepotBusSectionType(aTypeId));
}

/**
 * @brief Metadata for a facility type from game data.
 * 
 * Defines the physical and electrical properties of a facility,
 * including its grid footprint and I/O port locations.
 */
struct FacilityType {
    std::string id;
    std::string displayName;
    int powerConsumption = 0;  ///< Power usage in arbitrary units
    int tier = 1;              ///< Technology tier (affects costs/requirements)
    int gridW = 3;             ///< Width in grid cells
    int gridH = 3;             ///< Height in grid cells

    std::vector<Port> inputPorts;   ///< Input port locations (local coordinates)
    std::vector<Port> outputPorts;  ///< Output port locations (local coordinates)
};

/**
 * @brief Item quantity specification for recipes.
 */
struct RecipeItem {
    std::string itemId;  ///< Unique identifier for the item type
    int amount = 1;      ///< Quantity required/produced
};

/**
 * @brief Manufacturing formula for a facility.
 * 
 * Defines the input materials, output products, and processing time
 * for a specific production operation.
 */
struct Recipe {
    std::string id;         ///< Unique recipe identifier
    std::vector<RecipeItem> inputs;   ///< Required input materials
    std::vector<RecipeItem> outputs;  ///< Produced output materials
    std::string facilityId; ///< Facility type that can execute this recipe
    int craftingTime = 2;   ///< Production time in arbitrary units
};

/**
 * @brief Material/item definition.
 */
struct ItemDef {
    std::string id;     ///< Unique item identifier
    int tier = 1;       ///< Item tier/rarity
    bool isLiquid = false;  ///< Whether this item flows through pipes vs conveyors
};

/**
 * @brief Singleton manager for static game data loaded from JSON.
 * 
 * Provides read-only access to facility types, recipes, and item definitions.
 * Data is loaded once at startup from data/ directory JSON files.
 */
class GameData {
public:
    static GameData& instance();

    [[nodiscard]] const std::vector<FacilityType>& getFacilityTypes() const noexcept { 
        return facilityTypes_; 
    }
    
    [[nodiscard]] const std::vector<Recipe>& getRecipes() const noexcept { 
        return recipes_; 
    }
    
    [[nodiscard]] const std::vector<ItemDef>& getItems() const noexcept { 
        return items_; 
    }

    /**
     * @brief Looks up a facility type by ID.
     * @param id Facility type identifier
     * @return Pointer to facility type, or nullptr if not found
     */
    [[nodiscard]] const FacilityType* getFacilityType(const std::string& id) const noexcept;
    
    /**
     * @brief Looks up a recipe by ID.
     * @param id Recipe identifier
     * @return Pointer to recipe, or nullptr if not found
     */
    [[nodiscard]] const Recipe* getRecipe(const std::string& id) const noexcept;
    
    /**
     * @brief Finds all recipes compatible with a facility type.
     * @param facilityId Facility type identifier
     * @return Vector of pointers to compatible recipes (may be empty)
     */
    [[nodiscard]] std::vector<const Recipe*> getRecipesForFacility(const std::string& facilityId) const;

private:
    GameData();
    
    /// Loads all game data from JSON files in data/ directory
    void loadData();

    std::vector<FacilityType> facilityTypes_;
    std::vector<Recipe> recipes_;
    std::vector<ItemDef> items_;
    
    // Fast lookup indices
    std::unordered_map<std::string, size_t> facilityTypeIndex_;
    std::unordered_map<std::string, size_t> recipeIndex_;
};
