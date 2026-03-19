/** @file GameData.cpp - Handles loading of facilities, recipes, and items from JSON. */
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

const FacilityType* GameData::getFacilityType(const std::string& id) const {
    auto it = facilityTypeIndex_.find(id);
    if (it != facilityTypeIndex_.end()) return &facilityTypes_[it->second];
    return nullptr;
}

const Recipe* GameData::getRecipe(const std::string& id) const {
    auto it = recipeIndex_.find(id);
    if (it != recipeIndex_.end()) return &recipes_[it->second];
    return nullptr;
}

std::vector<const Recipe*> GameData::getRecipesForFacility(const std::string& facilityId) const {
    std::vector<const Recipe*> result;
    for (auto& r : recipes_) {
        if (r.facilityId == facilityId) result.push_back(&r);
    }
    return result;
}

void GameData::loadData() {
    try {
        // Load Facilities
        std::ifstream f_fac("data/facilities.json");
        if (f_fac.is_open()) {
            json j = json::parse(f_fac);
            for (auto& item : j) {
                FacilityType ft;
                ft.id = item["id"];
                ft.displayName = item["displayName"];
                ft.powerConsumption = item["powerConsumption"];
                ft.tier = item["tier"];
                ft.gridW = item["gridW"];
                ft.gridH = item["gridH"];
                facilityTypeIndex_[ft.id] = facilityTypes_.size();
                facilityTypes_.push_back(ft);
            }
        }

        // Load Items
        std::ifstream f_items("data/items.json");
        if (f_items.is_open()) {
            json j = json::parse(f_items);
            for (auto& item : j) {
                ItemDef it;
                it.id = item.value("id", "");
                it.tier = item.value("tier", 1);
                it.isLiquid = item.value("isLiquid", false);
                items_.push_back(it);
            }
        }

        // Load Recipes
        std::ifstream f_recipes("data/recipes.json");
        if (f_recipes.is_open()) {
            json j = json::parse(f_recipes);
            for (auto& item : j) {
                Recipe r;
                r.id = item.value("id", "");
                r.facilityId = item.value("facilityId", "");
                r.craftingTime = item.value("craftingTime", 2);
                if (item.contains("inputs")) {
                    for (auto& in : item["inputs"]) {
                        r.inputs.push_back({in.value("itemId", ""), in.value("amount", 1)});
                    }
                }
                if (item.contains("outputs")) {
                    for (auto& out : item["outputs"]) {
                        r.outputs.push_back({out.value("itemId", ""), out.value("amount", 1)});
                    }
                }
                recipeIndex_[r.id] = recipes_.size();
                recipes_.push_back(r);
            }
        }

    } catch (const std::exception& e) {
        std::cerr << "CRITICAL: Failed to load game data from JSON: " << e.what() << std::endl;
    }
}
