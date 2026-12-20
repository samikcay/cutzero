#include "presets.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <regex>
#include <sstream>

namespace cutzero {

std::map<std::string, MaterialProfile> build_default_materials() {
    std::map<std::string, MaterialProfile> mats;

    mats["birch18"] = MaterialProfile{
        "birch18", "18mm Baltic Birch Plywood",
        18.0, 680.0, 34.0, 0.85,
        2440.0, 1220.0, true, "#38bdf8"
    };

    mats["mdf18"] = MaterialProfile{
        "mdf18", "18mm Raw MDF",
        18.0, 740.0, 19.5, 0.92,
        2440.0, 1220.0, false, "#818cf8"
    };

    mats["acrylic6"] = MaterialProfile{
        "acrylic6", "6mm Cast Clear Acrylic",
        6.0, 1180.0, 58.0, 3.30,
        1220.0, 915.0, false, "#22d3ee"
    };

    mats["alu2"] = MaterialProfile{
        "alu2", "2.0mm 5052 Aluminum",
        2.0, 2680.0, 64.0, 9.20,
        2440.0, 1220.0, false, "#a78bfa"
    };

    mats["steel15"] = MaterialProfile{
        "steel15", "1.5mm Mild Steel Sheet",
        1.5, 7850.0, 42.0, 2.40,
        2440.0, 1220.0, false, "#60a5fa"
    };

    mats["cardboard7"] = MaterialProfile{
        "cardboard7", "7mm Double-Wall Cardboard",
        7.0, 220.0, 5.5, 0.78,
        1600.0, 1200.0, true, "#fbbf24"
    };

    return mats;
}

std::vector<ScenarioPreset> build_default_scenarios() {
    std::vector<ScenarioPreset> list;

    // 1. Nordic Cabinetry & Millwork Shop
    {
        ScenarioPreset s;
        s.id = "cabinetry";
        s.name = "Nordic Cabinetry & Millwork";
        s.subtitle = "18mm Baltic Birch & MDF kitchen run with panel saw kerf + grain lock";
        s.default_config = SolverConfig{CutMode::Guillotine, 3.2, 160.0, 160.0, true, 50, 0};

        s.remnants = {
            {"REM-101", StockType::Remnant, "birch18", 1220.0, 940.0, 47, "Rack A1", StockStatus::Available},
            {"REM-102", StockType::Remnant, "birch18", 1480.0, 680.0, 63, "Rack A2", StockStatus::Available},
            {"REM-103", StockType::Remnant, "birch18", 920.0, 780.0, 21, "Rack A3", StockStatus::Available},
            {"REM-104", StockType::Remnant, "birch18", 1180.0, 520.0, 34, "Wall Slot B", StockStatus::Available},
            {"REM-105", StockType::Remnant, "birch18", 760.0, 640.0, 88, "Old Bin C", StockStatus::Available},
            {"REM-106", StockType::Remnant, "mdf18", 1520.0, 740.0, 52, "Rack M1", StockStatus::Available},
            {"REM-107", StockType::Remnant, "mdf18", 1100.0, 620.0, 29, "Rack M2", StockStatus::Available},
            {"REM-108", StockType::Remnant, "mdf18", 880.0, 560.0, 74, "Rack M3", StockStatus::Available}
        };

        s.parts = {
            {"P-01", "Base Cabinet Side", "birch18", 720.0, 560.0, 4, true},
            {"P-02", "Upper Door Front", "birch18", 680.0, 395.0, 2, true},
            {"P-03", "Drawer Face Wide", "birch18", 790.0, 240.0, 3, true},
            {"P-04", "Adjustable Shelf", "birch18", 564.0, 310.0, 4, true},
            {"P-05", "Toe-Kick Plinth", "birch18", 1120.0, 140.0, 2, true},
            {"P-06", "Spice Rack Side", "birch18", 420.0, 260.0, 2, true},
            {"P-07", "Carcass Bottom", "mdf18", 764.0, 540.0, 2, false},
            {"P-08", "Drawer Box Side", "mdf18", 500.0, 180.0, 4, false},
            {"P-09", "Inner Divider", "mdf18", 520.0, 340.0, 2, false}
        };
        list.push_back(std::move(s));
    }

    // 2. University FabLab Laser Cutter
    {
        ScenarioPreset s;
        s.id = "fablab";
        s.name = "University FabLab Laser";
        s.subtitle = "6mm cast acrylic robotics enclosures nested with tight 0.2mm MaxRects kerf";
        s.default_config = SolverConfig{CutMode::MaxRects, 0.2, 110.0, 110.0, true, 50, 0};

        s.remnants = {
            {"REM-201", StockType::Remnant, "acrylic6", 620.0, 440.0, 18, "Laser Bin 1", StockStatus::Available},
            {"REM-202", StockType::Remnant, "acrylic6", 540.0, 380.0, 41, "Laser Bin 2", StockStatus::Available},
            {"REM-203", StockType::Remnant, "acrylic6", 460.0, 320.0, 55, "Scrap Tray A", StockStatus::Available},
            {"REM-204", StockType::Remnant, "acrylic6", 390.0, 310.0, 14, "Scrap Tray B", StockStatus::Available},
            {"REM-205", StockType::Remnant, "acrylic6", 510.0, 260.0, 67, "Student Shelf", StockStatus::Available},
            {"REM-206", StockType::Remnant, "acrylic6", 340.0, 290.0, 27, "Laser Bin 3", StockStatus::Available},
            {"REM-207", StockType::Remnant, "acrylic6", 430.0, 210.0, 49, "Shelf C", StockStatus::Available},
            {"REM-208", StockType::Remnant, "acrylic6", 300.0, 240.0, 92, "Old Bin", StockStatus::Available},
            {"REM-209", StockType::Remnant, "acrylic6", 280.0, 220.0, 33, "Tray D", StockStatus::Available}
        };

        s.parts = {
            {"L-01", "Rover Chassis Deck", "acrylic6", 420.0, 280.0, 2, false},
            {"L-02", "LiDAR Mount Plate", "acrylic6", 210.0, 180.0, 4, false},
            {"L-03", "Battery Bay Cover", "acrylic6", 260.0, 165.0, 3, false},
            {"L-04", "Side Bumper Rib", "acrylic6", 310.0, 110.0, 4, false},
            {"L-05", "Sensor Bracket", "acrylic6", 150.0, 120.0, 6, false},
            {"L-06", "Display Bezel", "acrylic6", 220.0, 140.0, 2, false},
            {"L-07", "Cable Guide Strip", "acrylic6", 290.0, 75.0, 3, false}
        };
        list.push_back(std::move(s));
    }

    // 3. Sheet-Metal HVAC & Enclosure Works
    {
        ScenarioPreset s;
        s.id = "sheetmetal";
        s.name = "HVAC & Sheet-Metal Works";
        s.subtitle = "High-carbon 2.0mm aluminum & 1.5mm mild steel industrial duct batch";
        s.default_config = SolverConfig{CutMode::Guillotine, 1.8, 150.0, 150.0, true, 50, 0};

        s.remnants = {
            {"REM-301", StockType::Remnant, "alu2", 1220.0, 820.0, 38, "Cantilever A", StockStatus::Available},
            {"REM-302", StockType::Remnant, "alu2", 1040.0, 640.0, 72, "Cantilever B", StockStatus::Available},
            {"REM-303", StockType::Remnant, "alu2", 860.0, 580.0, 19, "Metal Rack 2", StockStatus::Available},
            {"REM-304", StockType::Remnant, "steel15", 1360.0, 780.0, 44, "Bay S1", StockStatus::Available},
            {"REM-305", StockType::Remnant, "steel15", 980.0, 690.0, 81, "Bay S2", StockStatus::Available},
            {"REM-306", StockType::Remnant, "steel15", 1120.0, 540.0, 26, "Bay S3", StockStatus::Available}
        };

        s.parts = {
            {"M-01", "Heatsink Backplate", "alu2", 620.0, 420.0, 2, false},
            {"M-02", "Control Panel Door", "alu2", 540.0, 380.0, 2, false},
            {"M-03", "Vent Flange Frame", "alu2", 420.0, 290.0, 3, false},
            {"M-04", "Corner Gusset", "alu2", 260.0, 190.0, 4, false},
            {"M-05", "Duct Collar Side", "steel15", 720.0, 410.0, 2, false},
            {"M-06", "Damper Blade", "steel15", 580.0, 280.0, 4, false},
            {"M-07", "Plenum Access Lid", "steel15", 490.0, 340.0, 2, false}
        };
        list.push_back(std::move(s));
    }

    return list;
}

ScenarioPreset load_scenario_by_id(const std::string& id) {
    auto all = build_default_scenarios();
    for (auto& s : all) {
        if (s.id == id) return s;
    }
    return all.front();
}

std::vector<ExchangeListing> build_initial_exchange_listings(
    const std::map<std::string, MaterialProfile>& materials
) {
    auto make_listing = [&](const std::string& id, const std::string& board_id,
                            const std::string& shop, const std::string& district,
                            double dist_km, const std::string& mat_id,
                            double w, double h, double price, const std::string& use) {
        ExchangeListing l;
        l.id = id;
        l.board_id = board_id;
        l.workshop_name = shop;
        l.district = district;
        l.distance_km = dist_km;
        l.material_id = mat_id;
        auto it = materials.find(mat_id);
        if (it != materials.end()) {
            double area_m2 = (w * h) / 1e6;
            l.material_name = it->second.name;
            l.estimated_weight_kg = it->second.area_to_kg(area_m2);
            l.co2e_saved_kg = it->second.area_to_co2e_kg(area_m2);
        } else {
            l.material_name = mat_id;
        }
        l.width_mm = w;
        l.height_mm = h;
        l.price_usd = price;
        l.suggested_use = use;
        l.claimed = false;
        return l;
    };

    return {
        make_listing("EX-01", "EXT-412", "Alder & Oak Studio", "North Harbor", 1.4, "birch18",
                     980.0, 560.0, 0.0, "Architectural models, small shelving, speaker baffles"),
        make_listing("EX-02", "EXT-418", "ClearView Signage Co.", "Tech Quarter", 2.1, "acrylic6",
                     640.0, 410.0, 0.0, "Robot chassis decks, museum display cases, LED diffusers"),
        make_listing("EX-03", "EXT-425", "Meridian Duct & Sheet", "Foundry District", 3.6, "alu2",
                     820.0, 490.0, 14.0, "Drone frames, CNC brackets, thermal enclosures"),
        make_listing("EX-04", "EXT-431", "State Univ. Woodshop", "Campus East", 0.9, "mdf18",
                     1240.0, 620.0, 0.0, "Vacuum-form molds, jigs, student furniture prototypes"),
        make_listing("EX-05", "EXT-439", "Harbor Pack & Crate", "West Pier", 4.8, "cardboard7",
                     1120.0, 840.0, 0.0, "Scale mockups, protective transit dividers, school projects"),
        make_listing("EX-06", "EXT-444", "Ironworks Collective", "Mill District", 2.9, "steel15",
                     760.0, 530.0, 9.0, "Welding practice, mounting plates, utility toolboxes")
    };
}

namespace {

std::string trim(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

std::vector<CutPart> parse_cutlist_text(
    const std::string& text,
    const std::string& default_material_id,
    bool default_grain_locked,
    int start_seq
) {
    std::vector<CutPart> parsed;
    std::istringstream iss(text);
    std::string raw_line;
    int seq = start_seq;

    // Pre-normalize Unicode multiplication signs, mm suffixes, and adet/pcs tokens
    auto normalize_line = [](std::string s) {
        std::size_t pos = 0;
        // Replace UTF-8 "×" (\xC3\x97) with "x"
        while ((pos = s.find("\xC3\x97", pos)) != std::string::npos) {
            s.replace(pos, 2, "x");
            ++pos;
        }
        // Convert "4 adet 600x400" / "4 pcs 600x400" / "4 pc 600x400" -> "4x 600x400"
        s = std::regex_replace(s, std::regex(R"((\d+)\s*(?:adet|pcs|pc|pieces)\b)", std::regex::icase), "$1x");
        // Strip standalone "mm" unit suffixes after numbers ("600mm" / "600 mm" -> "600")
        s = std::regex_replace(s, std::regex(R"((\d+(?:\.\d+)?)\s*mm\b)", std::regex::icase), "$1");
        return trim(s);
    };

    // Pattern A: "4x 600x400 Cabinet Side [grain]" or "2 * 1100 x 450 Panel"
    std::regex pat_qty_first(R"(^\s*(\d+)\s*[xX\*]\s*(\d+(?:\.\d+)?)\s*[xX\*]\s*(\d+(?:\.\d+)?)\s*(.*)$)");
    // Pattern B: "600x400 x 4 Cabinet Side" or "600x400 Cabinet Side"
    std::regex pat_dims_first(R"(^\s*(\d+(?:\.\d+)?)\s*[xX\*]\s*(\d+(?:\.\d+)?)(?:\s*[xX\*]\s*(\d+))?\s*(.*)$)");
    // Pattern C1: Numbers-first CSV "800, 320, 3, Shelf" or "800; 320; Shelf"
    std::regex pat_csv_nums(R"(^\s*(\d+(?:\.\d+)?)\s*[,;]\s*(\d+(?:\.\d+)?)(?:\s*[,;]\s*(\d+))?(?:\s*[,;]\s*([^,;]+))?\s*$)");
    // Pattern C2: Label-first CSV "Shelf, 800, 320, 3"
    std::regex pat_csv_label(R"(^\s*([^,;]+)[,;]\s*(\d+(?:\.\d+)?)[,;]\s*(\d+(?:\.\d+)?)(?:[,;]\s*(\d+))?(?:[,;]\s*([^,;]+))?\s*$)");

    while (std::getline(iss, raw_line)) {
        std::string line = normalize_line(trim(raw_line));
        if (line.empty() || line[0] == '#') continue;

        std::string lower = to_lower(line);
        if (lower.find("width") != std::string::npos && lower.find("height") != std::string::npos) {
            continue; // skip CSV header row
        }

        bool grain = default_grain_locked;
        if (lower.find("no-grain") != std::string::npos || lower.find("rotate") != std::string::npos ||
            lower.find("free") != std::string::npos) {
            grain = false;
        } else if (lower.find("grain") != std::string::npos || lower.find("lock") != std::string::npos) {
            grain = true;
        }

        std::smatch m;
        int qty = 1;
        double w = 0.0, h = 0.0;
        std::string label;
        bool matched = false;

        if (std::regex_match(line, m, pat_qty_first)) {
            qty = std::max(1, std::stoi(m[1].str()));
            w = std::stod(m[2].str());
            h = std::stod(m[3].str());
            label = trim(m[4].str());
            matched = true;
        } else if (std::regex_match(line, m, pat_csv_nums)) {
            w = std::stod(m[1].str());
            h = std::stod(m[2].str());
            if (m[3].matched) qty = std::max(1, std::stoi(m[3].str()));
            if (m[4].matched) label = trim(m[4].str());
            matched = true;
        } else if (std::regex_match(line, m, pat_csv_label)) {
            label = trim(m[1].str());
            w = std::stod(m[2].str());
            h = std::stod(m[3].str());
            if (m[4].matched) qty = std::max(1, std::stoi(m[4].str()));
            matched = true;
        } else if (std::regex_match(line, m, pat_dims_first)) {
            w = std::stod(m[1].str());
            h = std::stod(m[2].str());
            if (m[3].matched) qty = std::max(1, std::stoi(m[3].str()));
            label = trim(m[4].str());
            matched = true;
        }

        if (!matched || w < 5.0 || h < 5.0 || qty > 500) continue;

        // Clean trailing annotations like [grain] or (rotate)
        label = std::regex_replace(label, std::regex(R"(\[[^\]]*\]|\([^\)]*\))"), "");
        label = trim(label);
        if (label.empty()) {
            label = "Parsed Part " + std::to_string(seq);
        }

        char id_buf[32];
        std::snprintf(id_buf, sizeof(id_buf), "P-%02d", seq++);
        parsed.push_back(CutPart{id_buf, label, default_material_id, w, h, qty, grain});
    }

    return parsed;
}

} // namespace cutzero
