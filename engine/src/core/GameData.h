/**
 * @file GameData.h
 * @brief Static game catalog definitions (facilities, recipes, items) and singleton loader.
 */
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

// ============================================================
// Static game data from Arknights: Endfield
// Translated from https://github.com/JamboChen/endfield-calc
// and FactoryBuildingTable / Logistics tables
// ============================================================

#include <nlohmann/json_fwd.hpp>

/**
 * @brief Active regional ruleset for AIC factory layout constraints.
 */
enum class RegionMode : uint8_t {
    ValleyIV = 0, ///< Valley IV: perimeter N/W Depot Bus IO, no Wolong/fluid facilities
    Wolong = 1    ///< Wolong (Wuling): Depot Bus Port/Section graph, external water entry, conduits
};

[[nodiscard]] inline const char* regionModeToString(RegionMode mode) noexcept {
    return (mode == RegionMode::Wolong) ? "wolong" : "valley_iv";
}

[[nodiscard]] inline RegionMode regionModeFromString(const std::string& value) noexcept {
    if (value == "wolong" || value == "wuling" || value == "domain_2") {
        return RegionMode::Wolong;
    }
    return RegionMode::ValleyIV;
}

/**
 * @brief Physical transport medium for a port, logical net, or routed path.
 */
enum class TransportKind : uint8_t {
    Conveyor = 0,          ///< Solid items via ground-level Transport Belt
    Pipe = 1,              ///< Liquids & gases via elevated Water/Fluid Pipe
    UndergroundConduit = 2 ///< Underground wireless conduit pair (Conduit Inlet -> Conduit Outlet)
};

[[nodiscard]] inline const char* transportKindToString(TransportKind kind) noexcept {
    if (kind == TransportKind::Pipe) return "pipe";
    if (kind == TransportKind::UndergroundConduit) return "conduit";
    return "conveyor";
}

[[nodiscard]] inline TransportKind transportKindFromString(const std::string& value) noexcept {
    if (value == "pipe" || value == "water" || value == "water_pipe") {
        return TransportKind::Pipe;
    }
    if (value == "conduit" || value == "underground_conduit" || value == "udpipe") {
        return TransportKind::UndergroundConduit;
    }
    return TransportKind::Conveyor;
}

/**
 * @brief 2D coordinate on the layout grid with directional normal and transport kind.
 *
 * Represents a port location and its outward-facing direction for
 * conveyor/pipe connections.
 */
struct Port {
    int x = 0, y = 0;    ///< Port position in grid coordinates
    int dx = 0, dy = 0;  ///< Direction normal pointing out of the building
    TransportKind kind = TransportKind::Conveyor; ///< Transport medium (belt vs pipe)

    bool operator==(const Port& o) const {
        return x == o.x && y == o.y && dx == o.dx && dy == o.dy && kind == o.kind;
    }
};

/// Maximum distance a power pylon can supply electricity
static constexpr float PYLON_RANGE = 6.0f;
/// Identifiers for power pylon facility types
static constexpr const char* PYLON_ID = "ITEM_PORT_POWER_DIFFUSER_1";
static constexpr const char* XIRANITE_PYLON_ID = "ITEM_PORT_POWER_DIFFUSER_2";

/// Belt logistics module IDs
static constexpr const char* LOG_BRIDGE_ID = "ITEM_LOG_CONNECTOR";
static constexpr const char* LOG_CONVERGER_ID = "ITEM_LOG_CONVERGER";
static constexpr const char* LOG_SPLITTER_ID = "ITEM_LOG_SPLITTER";
static constexpr const char* LOG_CONDITIONER_ID = "ITEM_LOG_CONDITIONER";

/// Pipe logistics module IDs
static constexpr const char* LOG_PIPE_BRIDGE_ID = "ITEM_LOG_PIPE_CONNECTOR";
static constexpr const char* LOG_PIPE_CONVERGER_ID = "ITEM_LOG_PIPE_CONVERGER";
static constexpr const char* LOG_PIPE_SPLITTER_ID = "ITEM_LOG_PIPE_SPLITTER";
static constexpr const char* LOG_PIPE_CONDITIONER_ID = "ITEM_LOG_PIPE_CONDITIONER";

/// IO facility IDs
static constexpr const char* LOADER_ID = "ITEM_PORT_LOADER_1";
static constexpr const char* UNLOADER_ID = "ITEM_PORT_UNLOADER_1";
static constexpr const char* SP_HUB_ID = "ITEM_PORT_SP_HUB_1";
static constexpr const char* SP_SUB_HUB_ID = "ITEM_PORT_SP_SUB_HUB_1";
static constexpr const char* DEPOT_BUS_PORT_ID = "ITEM_PORT_LOG_HONGS_BUS_SOURCE";
static constexpr const char* DEPOT_BUS_SECTION_ID = "ITEM_PORT_LOG_HONGS_BUS";

/// Underground pipe conduit IO IDs & straight-line Euclidean range limit (FactoryConst.udPipeConnectMaxLength)
static constexpr const char* PIPE_LOADER_1_ID = "ITEM_PORT_UDPIPE_LOADER_1";
static constexpr const char* PIPE_LOADER_2_ID = "ITEM_PORT_UDPIPE_LOADER_2";
static constexpr const char* PIPE_UNLOADER_1_ID = "ITEM_PORT_UDPIPE_UNLOADER_1";
static constexpr const char* PIPE_UNLOADER_2_ID = "ITEM_PORT_UDPIPE_UNLOADER_2";
static constexpr int UDPIPE_MAX_DISTANCE = 300;

/// External fluid & gas extractor facility IDs (docked outside grid boundary in Wolong)
static constexpr const char* PUMP_1_ID = "ITEM_PORT_PUMP_1";
static constexpr const char* PUMP_2_ID = "ITEM_PORT_PUMP_2";
static constexpr const char* GAS_PUMP_1_ID = "ITEM_PORT_GAS_PUMP_1";

[[nodiscard]] inline bool isBeltBridgeType(const std::string& typeId) {
    return typeId == LOG_BRIDGE_ID;
}

[[nodiscard]] inline bool isPipeBridgeType(const std::string& typeId) {
    return typeId == LOG_PIPE_BRIDGE_ID;
}

[[nodiscard]] inline bool isBridgeType(const std::string& typeId) {
    return isBeltBridgeType(typeId) || isPipeBridgeType(typeId);
}

[[nodiscard]] inline bool isConvergerType(const std::string& typeId) {
    return typeId == LOG_CONVERGER_ID || typeId == LOG_PIPE_CONVERGER_ID;
}

[[nodiscard]] inline bool isSplitterType(const std::string& typeId) {
    return typeId == LOG_SPLITTER_ID || typeId == LOG_PIPE_SPLITTER_ID;
}

[[nodiscard]] inline bool isConditionerType(const std::string& typeId) {
    return typeId == LOG_CONDITIONER_ID || typeId == LOG_PIPE_CONDITIONER_ID;
}

[[nodiscard]] inline bool isBeltLogisticsJunctionType(const std::string& typeId) {
    return typeId == LOG_CONVERGER_ID || typeId == LOG_SPLITTER_ID || typeId == LOG_CONDITIONER_ID;
}

[[nodiscard]] inline bool isPipeLogisticsJunctionType(const std::string& typeId) {
    return typeId == LOG_PIPE_CONVERGER_ID || typeId == LOG_PIPE_SPLITTER_ID || typeId == LOG_PIPE_CONDITIONER_ID;
}

[[nodiscard]] inline bool isLogisticsJunctionType(const std::string& typeId) {
    return isBeltLogisticsJunctionType(typeId) || isPipeLogisticsJunctionType(typeId);
}

[[nodiscard]] inline bool isLoaderOrUnloaderType(const std::string& typeId) {
    return typeId == LOADER_ID || typeId == UNLOADER_ID;
}

[[nodiscard]] inline bool isAICCoreType(const std::string& typeId) {
    return typeId == SP_HUB_ID || typeId == SP_SUB_HUB_ID;
}

[[nodiscard]] inline bool isDepotOutputProviderType(const std::string& typeId) {
    return typeId == UNLOADER_ID || isAICCoreType(typeId);
}

[[nodiscard]] inline bool isDepotInputSinkType(const std::string& typeId) {
    return typeId == LOADER_ID || isAICCoreType(typeId);
}

[[nodiscard]] inline bool isConduitInletType(const std::string& typeId) {
    return typeId == PIPE_LOADER_1_ID || typeId == PIPE_LOADER_2_ID;
}

[[nodiscard]] inline bool isConduitOutletType(const std::string& typeId) {
    return typeId == PIPE_UNLOADER_1_ID || typeId == PIPE_UNLOADER_2_ID;
}

[[nodiscard]] inline bool isPipeIOType(const std::string& typeId) {
    return isConduitInletType(typeId) || isConduitOutletType(typeId);
}

[[nodiscard]] inline bool canPairConduits(const std::string& srcTypeId, const std::string& dstTypeId) {
    return isConduitInletType(srcTypeId) && isConduitOutletType(dstTypeId);
}

[[nodiscard]] inline bool isExternalFluidExtractorType(const std::string& typeId) {
    return typeId == PUMP_1_ID || typeId == PUMP_2_ID || typeId == GAS_PUMP_1_ID;
}

[[nodiscard]] inline bool isPowerPylonType(const std::string& typeId) {
    return typeId == PYLON_ID || typeId == XIRANITE_PYLON_ID;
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
    if (isExternalFluidExtractorType(aTypeId) || isExternalFluidExtractorType(bTypeId)) {
        return true;
    }
    if ((isLoaderOrUnloaderType(aTypeId) && isBeltLogisticsJunctionType(bTypeId)) ||
        (isLoaderOrUnloaderType(bTypeId) && isBeltLogisticsJunctionType(aTypeId))) {
        return true;
    }
    if ((isPipeIOType(aTypeId) && isPipeLogisticsJunctionType(bTypeId)) ||
        (isPipeIOType(bTypeId) && isPipeLogisticsJunctionType(aTypeId))) {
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
 * including its grid footprint and transport-specific I/O port locations.
 */
struct FacilityType {
    std::string id;
    std::string displayName;
    int powerConsumption = 0;  ///< Power usage in arbitrary units
    int powerSupplyReach = 0;  ///< Chebyshev power coverage expansion (cells) if wireless pylon
    int tier = 1;              ///< Technology tier (affects costs/requirements)
    int gridW = 3;             ///< Width in grid cells
    int gridH = 3;             ///< Height in grid cells
    bool wolongOnly = false;   ///< True for Wuling-exclusive & fluid/gas facilities blocked in Valley IV

    /// Unified ports used by optimizer/router (conveyor ports first, then pipe ports).
    std::vector<Port> inputPorts;   ///< Input port locations (local coordinates)
    std::vector<Port> outputPorts;  ///< Output port locations (local coordinates)

    /// Transport-specific ports parsed from data/facilities.json.
    std::vector<Port> conveyorInputPorts;
    std::vector<Port> conveyorOutputPorts;
    std::vector<Port> waterPipeInputPorts;
    std::vector<Port> waterPipeOutputPorts;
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
    int gasEnv = 0;         ///< Optional gas environment requirement (0 = none)
};

/**
 * @brief Material/item definition.
 */
struct ItemDef {
    std::string id;          ///< Unique item identifier
    std::string displayName; ///< Human-readable display name
    int tier = 1;            ///< Item tier/rarity
    bool isLiquid = false;   ///< Liquid transported via pipes
    bool isGas = false;      ///< Gas transported via pipes (v1.4+)
    bool asTarget = true;    ///< Whether item can be selected as a production target

    [[nodiscard]] bool isPiped() const noexcept { return isLiquid || isGas; }
};

/**
 * @brief Localized display names for a single language loaded from data/lang/<lang>.json.
 */
struct LocaleTable {
    std::unordered_map<std::string, std::string> facilities; ///< Uppercase facility ID -> display name
    std::unordered_map<std::string, std::string> items;      ///< Uppercase item ID -> display name
};

/**
 * @brief Singleton manager for static game data loaded from JSON.
 *
 * Provides read-only access to facility types, recipes, item definitions,
 * and localized display-name tables loaded from data/ and data/lang/.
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

    [[nodiscard]] const std::map<std::string, LocaleTable>& getLocales() const noexcept {
        return locales_;
    }

    /**
     * @brief Resolves a localized display name for a facility ID (case-insensitive ASCII ID).
     *
     * Lookup order: requested locale -> "en" locale -> FacilityType::displayName -> raw ID.
     */
    [[nodiscard]] std::string getFacilityDisplayName(const std::string& id,
                                                     const std::string& lang = "en") const;

    /**
     * @brief Resolves a localized display name for an item ID (case-insensitive ASCII ID).
     *
     * Lookup order: requested locale -> "en" locale -> ItemDef::displayName -> raw ID.
     */
    [[nodiscard]] std::string getItemDisplayName(const std::string& id,
                                                 const std::string& lang = "en") const;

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
     * @brief Looks up an item definition by ID.
     * @param id Item identifier
     * @return Pointer to item definition, or nullptr if not found
     */
    [[nodiscard]] const ItemDef* getItem(const std::string& id) const noexcept;

    /**
     * @brief Returns true if the item is a liquid or gas transported through pipes.
     */
    [[nodiscard]] bool isPipedItem(const std::string& itemId) const noexcept;

    /**
     * @brief Returns true if the facility type is allowed in the given region mode.
     */
    [[nodiscard]] bool isAllowedInRegion(const std::string& typeId, RegionMode region) const noexcept {
        if (region == RegionMode::Wolong) return true;
        const auto* ft = getFacilityType(typeId);
        return ft == nullptr || !ft->wolongOnly;
    }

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

    /// Loads localized display names from data/lang/*.json and populates default English names
    void loadTranslations();

    std::vector<FacilityType> facilityTypes_;
    std::vector<Recipe> recipes_;
    std::vector<ItemDef> items_;
    std::map<std::string, LocaleTable> locales_;

    // Fast lookup indices
    std::unordered_map<std::string, size_t> facilityTypeIndex_;
    std::unordered_map<std::string, size_t> recipeIndex_;
    std::unordered_map<std::string, size_t> itemIndex_;
};
