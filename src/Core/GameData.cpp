/** 
 * @file GameData.cpp 
 * @brief Loads facility types, recipes, and items from JSON data files.
 */
#include "GameData.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>

using json = nlohmann::json;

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
                ft.tier = item.value("tier", 1);
                ft.gridW = item.value("gridW", 3);
                ft.gridH = item.value("gridH", 3);

                // Configure ports based on facility type
                if (ft.id == "ITEM_PORT_SP_HUB_1") {
                    // Sub PAC custom port layout
                    // Input ports (i): left/right mid row (y=0 and y=8, x=1..7)
                    for (int x = 1; x <= 7; ++x) {
                        ft.inputPorts.push_back({x, 0, 0, 1});  // Top row, facing down
                        ft.inputPorts.push_back({x, 8, 0, -1}); // Bottom row, facing up
                    }
                    // Output ports (o): left/right, y=1,4,7
                    for (int y : {1, 4, 7}) {
                        ft.outputPorts.push_back({0, y, 1, 0}); // Left edge, facing right
                        ft.outputPorts.push_back({8, y, -1, 0}); // Right edge, facing left
                    }
                } else if (ft.id.find("POWER_DIFFUSER") != std::string::npos) {
                    // Pylons have no IO ports
                } else if (isConvergerType(ft.id)) {
                    // Converger: 3-way input (left/right/top) to 1-way output (bottom)
                    ft.inputPorts.push_back({0, 0, -1, 0});
                    ft.inputPorts.push_back({0, 0, 1, 0});
                    ft.inputPorts.push_back({0, 0, 0, -1});
                    ft.outputPorts.push_back({0, 0, 0, 1});
                } else if (isSplitterType(ft.id)) {
                    // Splitter: 1-way input (top) to 3-way output (left/right/bottom)
                    ft.inputPorts.push_back({0, 0, 0, -1});
                    ft.outputPorts.push_back({0, 0, -1, 0});
                    ft.outputPorts.push_back({0, 0, 1, 0});
                    ft.outputPorts.push_back({0, 0, 0, 1});
                } else if (isBridgeType(ft.id)) {
                    // Belt bridge is a passive logistics marker with no direct ports.
                } else if (ft.gridW == 3 && ft.gridH == 1) {
                    // 3x1 Loader/Unloader: center cell is the port
                    if (ft.id.find("UNLOADER") != std::string::npos) {
                        ft.outputPorts.push_back({1, 0, 0, 1}); // Output on bottom
                    } else if (ft.id.find("LOADER") != std::string::npos) {
                        ft.inputPorts.push_back({1, 0, 0, -1}); // Input on top
                    }
                } else {
                    // Standard facilities: top edge = inputs, bottom edge = outputs
                    for (int x = 0; x < ft.gridW; x++) {
                        ft.inputPorts.push_back({x, 0, 0, -1});
                    }
                    for (int x = 0; x < ft.gridW; x++) {
                        ft.outputPorts.push_back({x, ft.gridH - 1, 0, 1});
                    }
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
                
                it.tier = item.value("tier", 1);
                it.isLiquid = item.value("isLiquid", false);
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
