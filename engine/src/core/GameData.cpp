/** 
 * @file GameData.cpp 
 * @brief Loads facility types, recipes, and items from JSON data files.
 */
#include "core/GameData.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>

using json = nlohmann::json;

namespace {

std::vector<Port> parsePortArray(const json& obj, const char* key, TransportKind kind) {
    std::vector<Port> ports;
    if (!obj.contains(key) || !obj[key].is_array()) return ports;
    const auto& arr = obj[key];
    ports.reserve(arr.size());
    for (const auto& entry : arr) {
        if (!entry.is_object()) continue;
        Port p;
        p.x = entry.value("x", 0);
        p.y = entry.value("y", 0);
        p.dx = entry.value("dx", 0);
        p.dy = entry.value("dy", 0);
        p.kind = kind;
        ports.push_back(p);
    }
    return ports;
}

} // namespace

GameData& GameData::instance() {
    static GameData inst;
    return inst;
}

GameData::GameData() {
    loadData();
}

const FacilityType* GameData::getFacilityType(const std::string& id) const noexcept {
    auto it = facilityTypeIndex_.find(id);
    if (it != facilityTypeIndex_.end()) {
        return &facilityTypes_[it->second];
    }
    return nullptr;
}

const Recipe* GameData::getRecipe(const std::string& id) const noexcept {
    auto it = recipeIndex_.find(id);
    if (it != recipeIndex_.end()) {
        return &recipes_[it->second];
    }
    return nullptr;
}

const ItemDef* GameData::getItem(const std::string& id) const noexcept {
    auto it = itemIndex_.find(id);
    if (it != itemIndex_.end()) {
        return &items_[it->second];
    }
    return nullptr;
}

bool GameData::isPipedItem(const std::string& itemId) const noexcept {
    const auto* item = getItem(itemId);
    return item != nullptr && item->isPiped();
}

std::vector<const Recipe*> GameData::getRecipesForFacility(const std::string& facilityId) const {
    std::vector<const Recipe*> result;
    result.reserve(8); // Typical number of recipes per facility
    for (const auto& r : recipes_) {
        if (r.facilityId == facilityId) {
            result.push_back(&r);
        }
    }
    return result;
}

void GameData::loadData() {
    try {
        // Load facility types
        std::ifstream f_fac("data/facilities.json");
        if (!f_fac.is_open()) {
            std::cerr << "WARNING: Could not open data/facilities.json - facility data unavailable\n";
        } else {
            json j = json::parse(f_fac);
            facilityTypes_.reserve(j.size());

            for (const auto& item : j) {
                FacilityType ft;
                ft.id = item.value("id", "");
                if (ft.id.empty()) continue; // Skip invalid entries

                ft.displayName = item.value("displayName", ft.id);
                ft.powerConsumption = item.value("powerConsumption", 0);
                ft.powerSupplyReach = item.value(
                    "powerSupplyReach",
                    isPowerPylonType(ft.id) ? static_cast<int>(PYLON_RANGE) - 1 : 0);
                ft.tier = item.value("tier", 1);
                ft.gridW = item.value("gridW", 3);
                ft.gridH = item.value("gridH", 3);
                ft.wolongOnly = item.value("wolongOnly", false);

                ft.conveyorInputPorts = parsePortArray(item, "conveyorInputPorts", TransportKind::Conveyor);
                ft.conveyorOutputPorts = parsePortArray(item, "conveyorOutputPorts", TransportKind::Conveyor);
                ft.waterPipeInputPorts = parsePortArray(item, "waterPipeInputPorts", TransportKind::Pipe);
                ft.waterPipeOutputPorts = parsePortArray(item, "waterPipeOutputPorts", TransportKind::Pipe);

                const bool hasTransportSpecificPorts =
                    item.contains("conveyorInputPorts") ||
                    item.contains("conveyorOutputPorts") ||
                    item.contains("waterPipeInputPorts") ||
                    item.contains("waterPipeOutputPorts");

                if (hasTransportSpecificPorts) {
                    ft.inputPorts.reserve(ft.conveyorInputPorts.size() + ft.waterPipeInputPorts.size());
                    ft.inputPorts.insert(ft.inputPorts.end(),
                                         ft.conveyorInputPorts.begin(), ft.conveyorInputPorts.end());
                    ft.inputPorts.insert(ft.inputPorts.end(),
                                         ft.waterPipeInputPorts.begin(), ft.waterPipeInputPorts.end());

                    ft.outputPorts.reserve(ft.conveyorOutputPorts.size() + ft.waterPipeOutputPorts.size());
                    ft.outputPorts.insert(ft.outputPorts.end(),
                                          ft.conveyorOutputPorts.begin(), ft.conveyorOutputPorts.end());
                    ft.outputPorts.insert(ft.outputPorts.end(),
                                          ft.waterPipeOutputPorts.begin(), ft.waterPipeOutputPorts.end());
                } else {
                    // Fallback port configuration for custom/legacy entries without explicit JSON ports
                    if (ft.id == "ITEM_PORT_SP_HUB_1" || ft.id == "ITEM_PORT_SP_SUB_HUB_1") {
                        for (int x = 1; x <= 7; ++x) {
                            ft.conveyorInputPorts.push_back({x, 0, 0, -1, TransportKind::Conveyor});
                            ft.conveyorInputPorts.push_back({x, 8, 0, 1, TransportKind::Conveyor});
                        }
                        for (int y : {1, 4, 7}) {
                            ft.conveyorOutputPorts.push_back({0, y, -1, 0, TransportKind::Conveyor});
                            ft.conveyorOutputPorts.push_back({8, y, 1, 0, TransportKind::Conveyor});
                        }
                    } else if (ft.id.find("POWER_DIFFUSER") != std::string::npos ||
                               ft.id.find("HONGS_BUS") != std::string::npos ||
                               isBridgeType(ft.id)) {
                        // Pylons, Wolong IO bus, and passive bridges have no IO ports
                    } else if (isConvergerType(ft.id)) {
                        const TransportKind kind = isPipeLogisticsJunctionType(ft.id)
                            ? TransportKind::Pipe : TransportKind::Conveyor;
                        auto& ins = (kind == TransportKind::Pipe) ? ft.waterPipeInputPorts : ft.conveyorInputPorts;
                        auto& outs = (kind == TransportKind::Pipe) ? ft.waterPipeOutputPorts : ft.conveyorOutputPorts;
                        ins.push_back({0, 0, -1, 0, kind});
                        ins.push_back({0, 0, 1, 0, kind});
                        ins.push_back({0, 0, 0, -1, kind});
                        outs.push_back({0, 0, 0, 1, kind});
                    } else if (isSplitterType(ft.id)) {
                        const TransportKind kind = isPipeLogisticsJunctionType(ft.id)
                            ? TransportKind::Pipe : TransportKind::Conveyor;
                        auto& ins = (kind == TransportKind::Pipe) ? ft.waterPipeInputPorts : ft.conveyorInputPorts;
                        auto& outs = (kind == TransportKind::Pipe) ? ft.waterPipeOutputPorts : ft.conveyorOutputPorts;
                        ins.push_back({0, 0, 0, -1, kind});
                        outs.push_back({0, 0, -1, 0, kind});
                        outs.push_back({0, 0, 1, 0, kind});
                        outs.push_back({0, 0, 0, 1, kind});
                    } else if (isConditionerType(ft.id)) {
                        const TransportKind kind = isPipeLogisticsJunctionType(ft.id)
                            ? TransportKind::Pipe : TransportKind::Conveyor;
                        auto& ins = (kind == TransportKind::Pipe) ? ft.waterPipeInputPorts : ft.conveyorInputPorts;
                        auto& outs = (kind == TransportKind::Pipe) ? ft.waterPipeOutputPorts : ft.conveyorOutputPorts;
                        ins.push_back({0, 0, 0, -1, kind});
                        outs.push_back({0, 0, 0, 1, kind});
                    } else if (ft.gridW == 3 && ft.gridH == 1) {
                        if (ft.id.find("UNLOADER") != std::string::npos) {
                            ft.conveyorOutputPorts.push_back({1, 0, 0, 1, TransportKind::Conveyor});
                        } else if (ft.id.find("LOADER") != std::string::npos) {
                            ft.conveyorInputPorts.push_back({1, 0, 0, -1, TransportKind::Conveyor});
                        }
                    } else {
                        for (int x = 0; x < ft.gridW; x++) {
                            ft.conveyorInputPorts.push_back({x, 0, 0, -1, TransportKind::Conveyor});
                        }
                        for (int x = 0; x < ft.gridW; x++) {
                            ft.conveyorOutputPorts.push_back({x, ft.gridH - 1, 0, 1, TransportKind::Conveyor});
                        }
                    }

                    ft.inputPorts.insert(ft.inputPorts.end(),
                                         ft.conveyorInputPorts.begin(), ft.conveyorInputPorts.end());
                    ft.inputPorts.insert(ft.inputPorts.end(),
                                         ft.waterPipeInputPorts.begin(), ft.waterPipeInputPorts.end());
                    ft.outputPorts.insert(ft.outputPorts.end(),
                                          ft.conveyorOutputPorts.begin(), ft.conveyorOutputPorts.end());
                    ft.outputPorts.insert(ft.outputPorts.end(),
                                          ft.waterPipeOutputPorts.begin(), ft.waterPipeOutputPorts.end());
                }

                facilityTypeIndex_[ft.id] = facilityTypes_.size();
                facilityTypes_.push_back(std::move(ft));
            }
        }

        // Load items
        std::ifstream f_items("data/items.json");
        if (!f_items.is_open()) {
            std::cerr << "WARNING: Could not open data/items.json - item data unavailable\n";
        } else {
            json j = json::parse(f_items);
            items_.reserve(j.size());

            for (const auto& item : j) {
                ItemDef it;
                it.id = item.value("id", "");
                if (it.id.empty()) continue;

                it.displayName = item.value("displayName", it.id);
                it.tier = item.value("tier", 1);
                it.isLiquid = item.value("isLiquid", false);
                it.isGas = item.value("isGas", false);
                it.asTarget = item.value("asTarget", true);
                itemIndex_[it.id] = items_.size();
                items_.push_back(std::move(it));
            }
        }

        // Load recipes
        std::ifstream f_recipes("data/recipes.json");
        if (!f_recipes.is_open()) {
            std::cerr << "WARNING: Could not open data/recipes.json - recipe data unavailable\n";
        } else {
            json j = json::parse(f_recipes);
            recipes_.reserve(j.size());

            for (const auto& item : j) {
                Recipe r;
                r.id = item.value("id", "");
                if (r.id.empty()) continue;

                r.facilityId = item.value("facilityId", "");
                r.craftingTime = item.value("craftingTime", 2);
                r.gasEnv = item.value("gasEnv", 0);

                if (item.contains("inputs")) {
                    for (const auto& in : item["inputs"]) {
                        r.inputs.push_back({
                            in.value("itemId", ""),
                            in.value("amount", 1)
                        });
                    }
                }

                if (item.contains("outputs")) {
                    for (const auto& out : item["outputs"]) {
                        r.outputs.push_back({
                            out.value("itemId", ""),
                            out.value("amount", 1)
                        });
                    }
                }

                recipeIndex_[r.id] = recipes_.size();
                recipes_.push_back(std::move(r));
            }
        }

        std::cout << "Loaded game data: "
                  << facilityTypes_.size() << " facilities, "
                  << recipes_.size() << " recipes, "
                  << items_.size() << " items\n";

    } catch (const json::parse_error& e) {
        std::cerr << "ERROR: JSON parse error while loading game data: " << e.what() << "\n";
    } catch (const std::exception& e) {
        std::cerr << "ERROR: Failed to load game data: " << e.what() << "\n";
    }
}
