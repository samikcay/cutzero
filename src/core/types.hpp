#pragma once

#include <string>
#include <vector>

namespace cutzero {

constexpr double kEps = 1e-6;

enum class CutMode {
    Guillotine,
    MaxRects
};

enum class StockType {
    FreshSheet,
    Remnant
};

enum class StockStatus {
    Available,
    Consumed,
    ListedOnExchange
};

struct Rect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
};

struct MaterialProfile {
    std::string id;
    std::string name;
    double thickness_mm = 18.0;
    double density_kg_m3 = 680.0;
    double cost_per_m2_usd = 24.0;
    double co2e_per_kg = 0.9;
    double default_sheet_w_mm = 2440.0;
    double default_sheet_h_mm = 1220.0;
    bool default_grain_locked = false;
    std::string color_hex = "#38bdf8";

    double area_to_kg(double area_m2) const {
        return area_m2 * (thickness_mm / 1000.0) * density_kg_m3;
    }

    double area_to_co2e_kg(double area_m2) const {
        return area_to_kg(area_m2) * co2e_per_kg;
    }

    double area_to_cost_usd(double area_m2) const {
        return area_m2 * cost_per_m2_usd;
    }
};

struct StockBoard {
    std::string id;
    StockType type = StockType::Remnant;
    std::string material_id;
    double width_mm = 0.0;
    double height_mm = 0.0;
    int age_days = 0;
    std::string location_tag = "Rack A";
    StockStatus status = StockStatus::Available;
};

struct CutPart {
    std::string id;
    std::string label;
    std::string material_id;
    double width_mm = 0.0;
    double height_mm = 0.0;
    int quantity = 1;
    bool grain_locked = false;
};

struct PartInstance {
    std::string part_id;
    std::string label;
    std::string material_id;
    int instance_index = 1;
    double w = 0.0;
    double h = 0.0;
    bool grain_locked = false;
};

struct SolverConfig {
    CutMode mode = CutMode::Guillotine;
    double kerf_mm = 3.2;
    double min_remnant_w_mm = 150.0;
    double min_remnant_h_mm = 150.0;
    bool offcut_first = true;
    int time_budget_ms = 45;
    int threads = 0; // 0 = auto detect up to 16
};

struct PlacedPart {
    std::string part_id;
    std::string label;
    int instance_index = 1;
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    bool rotated = false;
    bool grain_locked = false;
    int cut_order = 0;
    int released_at_step = 0;
};

struct CutStep {
    int step_number = 0;
    bool is_vertical = false;
    double x1 = 0.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 0.0;
    double kerf_mm = 0.0;
    std::string description;
};

struct LeftoverRect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    bool reusable = false;
    bool baseline_kept_slab = false;
    std::string harvested_remnant_id;
};

struct BoardLayout {
    std::string board_id;
    StockType board_type = StockType::FreshSheet;
    std::string material_id;
    std::string material_name;
    double width_mm = 0.0;
    double height_mm = 0.0;
    int age_days = 0;
    std::string location_tag;
    std::vector<PlacedPart> placements;
    std::vector<CutStep> cut_steps;
    std::vector<LeftoverRect> leftovers;
    double used_parts_area_m2 = 0.0;
    double reusable_remnant_area_m2 = 0.0;
    double baseline_kept_slab_area_m2 = 0.0;
    double untracked_clutter_area_m2 = 0.0;
    double kerf_and_scrap_area_m2 = 0.0;
    double utilization_pct = 0.0;
    double effective_yield_pct = 0.0;
};

struct ImpactMetrics {
    int fresh_sheets_used = 0;
    int remnants_consumed = 0;
    int new_remnants_harvested = 0;
    int unplaced_parts_count = 0;
    std::vector<std::string> unplaced_labels;
    double total_board_area_m2 = 0.0;
    double parts_area_m2 = 0.0;
    double reusable_area_m2 = 0.0;
    double immediate_scrap_area_m2 = 0.0;
    double untracked_clutter_area_m2 = 0.0;
    double kept_slab_area_m2 = 0.0;
    double true_waste_area_m2 = 0.0;
    double true_waste_pct = 0.0;
    double true_waste_kg = 0.0;
    double material_cost_usd = 0.0;
    double embodied_co2e_kg = 0.0;
};

struct ComparisonDelta {
    int fresh_sheets_saved = 0;
    double waste_reduced_m2 = 0.0;
    double waste_reduced_kg = 0.0;
    double co2e_saved_kg = 0.0;
    double cost_saved_usd = 0.0;
    double waste_reduction_pct = 0.0;
};

struct ConvergencePoint {
    int iteration = 0;
    double best_cost = 0.0;
    double waste_pct = 0.0;
};

struct OptimizationReport {
    SolverConfig config;
    std::vector<BoardLayout> cutzero_layouts;
    std::vector<BoardLayout> baseline_layouts;
    ImpactMetrics cutzero_metrics;
    ImpactMetrics baseline_metrics;
    ComparisonDelta savings;
    int iterations_evaluated = 0;
    int threads_used = 1;
    double solve_time_ms = 0.0;
    std::vector<ConvergencePoint> convergence_history;
};

struct ExchangeListing {
    std::string id;
    std::string board_id;
    std::string workshop_name;
    std::string district;
    double distance_km = 1.0;
    std::string material_id;
    std::string material_name;
    double width_mm = 0.0;
    double height_mm = 0.0;
    double estimated_weight_kg = 0.0;
    double co2e_saved_kg = 0.0;
    double price_usd = 0.0;
    std::string suggested_use;
    bool claimed = false;
    std::string claimed_by;
};

struct Point2D {
    double x = 0.0;
    double y = 0.0;
};

struct VisionMeasurementResult {
    bool ok = false;
    std::string error;
    double width_mm = 0.0;
    double height_mm = 0.0;
    double usable_w_mm = 0.0;
    double usable_h_mm = 0.0;
    double top_edge_mm = 0.0;
    double bottom_edge_mm = 0.0;
    double left_edge_mm = 0.0;
    double right_edge_mm = 0.0;
    double avg_angle_error_deg = 0.0;
    double confidence_pct = 0.0;
    double area_m2 = 0.0;
    std::vector<Point2D> rectified_corners_mm;
};

struct HarvestedLabel {
    std::string remnant_id;
    std::string material_id;
    std::string material_name;
    double width_mm = 0.0;
    double height_mm = 0.0;
    double area_m2 = 0.0;
    std::string location_tag;
    std::string source_board_id;
};

struct CumulativeStats {
    int jobs_committed = 0;
    int sheets_saved = 0;
    int remnants_reused = 0;
    int remnants_harvested = 0;
    double waste_diverted_kg = 0.0;
    double co2e_avoided_kg = 0.0;
    double cost_saved_usd = 0.0;
    int community_claims = 0;
    double community_diverted_kg = 0.0;
    double community_co2e_kg = 0.0;
};

inline std::string cut_mode_to_string(CutMode m) {
    return m == CutMode::Guillotine ? "GUILLOTINE" : "MAXRECTS";
}

inline CutMode cut_mode_from_string(const std::string& s) {
    if (s == "MAXRECTS" || s == "maxrects" || s == "CNC" || s == "LASER") return CutMode::MaxRects;
    return CutMode::Guillotine;
}

inline std::string stock_type_to_string(StockType t) {
    return t == StockType::FreshSheet ? "FRESH_SHEET" : "REMNANT";
}

inline std::string stock_status_to_string(StockStatus s) {
    switch (s) {
        case StockStatus::Available: return "AVAILABLE";
        case StockStatus::Consumed: return "CONSUMED";
        case StockStatus::ListedOnExchange: return "LISTED_ON_EXCHANGE";
    }
    return "AVAILABLE";
}

} // namespace cutzero
