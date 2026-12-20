#pragma once

#include "../core/types.hpp"

#include <map>
#include <string>
#include <vector>

namespace cutzero {

struct ScenarioPreset {
    std::string id;
    std::string name;
    std::string subtitle;
    SolverConfig default_config;
    std::vector<StockBoard> remnants;
    std::vector<CutPart> parts;
};

std::map<std::string, MaterialProfile> build_default_materials();

std::vector<ScenarioPreset> build_default_scenarios();

ScenarioPreset load_scenario_by_id(const std::string& id);

std::vector<ExchangeListing> build_initial_exchange_listings(
    const std::map<std::string, MaterialProfile>& materials
);

// Parses loose text or CSV cut lists such as:
//   4x 600x400 Cabinet Side [grain]
//   Shelf, 800, 320, 3
//   2 * 1100 x 450 Door Panel
std::vector<CutPart> parse_cutlist_text(
    const std::string& text,
    const std::string& default_material_id,
    bool default_grain_locked,
    int start_seq = 1
);

} // namespace cutzero
