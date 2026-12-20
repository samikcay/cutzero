#include "impact.hpp"

#include <algorithm>
#include <cstdio>

namespace cutzero {

ImpactMetrics compute_impact_metrics(
    const std::vector<BoardLayout>& layouts,
    const std::map<std::string, MaterialProfile>& materials,
    int unplaced_count,
    const std::vector<std::string>& unplaced_labels,
    bool is_baseline_shop
) {
    ImpactMetrics m;
    m.unplaced_parts_count = unplaced_count;
    m.unplaced_labels = unplaced_labels;

    for (const auto& layout : layouts) {
        auto it = materials.find(layout.material_id);
        if (it == materials.end()) continue;
        const MaterialProfile& mat = it->second;

        double board_area_m2 = (layout.width_mm * layout.height_mm) / 1e6;
        m.total_board_area_m2 += board_area_m2;
        m.parts_area_m2 += layout.used_parts_area_m2;

        if (layout.board_type == StockType::FreshSheet) {
            ++m.fresh_sheets_used;
            m.material_cost_usd += mat.area_to_cost_usd(board_area_m2);
            m.embodied_co2e_kg += mat.area_to_co2e_kg(board_area_m2);
        } else {
            ++m.remnants_consumed;
            // Reused remnant carries $0 fresh purchase cost and avoids virgin embodied emissions
        }

        double true_waste_this_board = 0.0;
        if (!is_baseline_shop) {
            double reusable_this_board = 0.0;
            for (const auto& lo : layout.leftovers) {
                if (lo.reusable) {
                    reusable_this_board += (lo.w * lo.h) / 1e6;
                    ++m.new_remnants_harvested;
                }
            }
            double immediate_scrap = std::max(0.0, board_area_m2 - layout.used_parts_area_m2 - reusable_this_board);
            m.reusable_area_m2 += reusable_this_board;
            m.immediate_scrap_area_m2 += immediate_scrap;
            m.untracked_clutter_area_m2 += 0.0;
            true_waste_this_board = immediate_scrap;
        } else {
            double kept_slab = 0.0;
            double untracked_clutter = 0.0;
            for (const auto& lo : layout.leftovers) {
                if (lo.baseline_kept_slab) {
                    kept_slab += (lo.w * lo.h) / 1e6;
                } else if (lo.reusable) {
                    untracked_clutter += (lo.w * lo.h) / 1e6;
                }
            }
            double immediate_scrap = std::max(0.0, board_area_m2 - layout.used_parts_area_m2 - kept_slab - untracked_clutter);
            m.kept_slab_area_m2 += kept_slab;
            m.reusable_area_m2 += kept_slab;
            m.untracked_clutter_area_m2 += untracked_clutter;
            m.immediate_scrap_area_m2 += immediate_scrap;
            // Realistic accounting: large kept slabs leaning on the wall are NOT counted as immediate trash.
            // Only sawdust/trim slivers plus small/medium unindexed scraps go to waste.
            true_waste_this_board = immediate_scrap + untracked_clutter;
        }

        m.true_waste_area_m2 += true_waste_this_board;
        m.true_waste_kg += mat.area_to_kg(true_waste_this_board);
    }

    if (m.total_board_area_m2 > kEps) {
        m.true_waste_pct = (m.true_waste_area_m2 / m.total_board_area_m2) * 100.0;
    } else {
        m.true_waste_pct = 0.0;
    }

    return m;
}

ComparisonDelta compute_comparison_delta(
    const ImpactMetrics& cutzero,
    const ImpactMetrics& baseline
) {
    ComparisonDelta d;
    d.fresh_sheets_saved = baseline.fresh_sheets_used - cutzero.fresh_sheets_used;
    d.waste_reduced_m2 = baseline.true_waste_area_m2 - cutzero.true_waste_area_m2;
    d.waste_reduced_kg = baseline.true_waste_kg - cutzero.true_waste_kg;
    d.co2e_saved_kg = baseline.embodied_co2e_kg - cutzero.embodied_co2e_kg;
    d.cost_saved_usd = baseline.material_cost_usd - cutzero.material_cost_usd;

    if (baseline.true_waste_area_m2 > kEps) {
        d.waste_reduction_pct = ((baseline.true_waste_area_m2 - cutzero.true_waste_area_m2) /
                                 baseline.true_waste_area_m2) * 100.0;
    } else {
        d.waste_reduction_pct = 0.0;
    }
    return d;
}

void assign_preview_remnant_ids(std::vector<BoardLayout>& layouts, int next_sequence_start) {
    int seq = next_sequence_start;
    for (auto& layout : layouts) {
        for (auto& lo : layout.leftovers) {
            if (lo.reusable) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "REM-%03d", seq++);
                lo.harvested_remnant_id = buf;
            }
        }
    }
}

} // namespace cutzero
