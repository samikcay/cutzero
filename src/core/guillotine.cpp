#include "guillotine.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>

namespace cutzero {

namespace {

std::string fmt_mm(double v) {
    std::ostringstream oss;
    if (std::fabs(v - std::round(v)) < 0.05) {
        oss << static_cast<long long>(std::llround(v));
    } else {
        oss << std::fixed << std::setprecision(1) << v;
    }
    return oss.str();
}

void score_fit(
    const Rect& free_rect,
    double pw,
    double ph,
    GuillotineFitRule rule,
    double& primary,
    double& secondary
) {
    double rem_w = free_rect.w - pw;
    double rem_h = free_rect.h - ph;
    double area_fit = free_rect.w * free_rect.h - pw * ph;
    double short_fit = std::min(rem_w, rem_h);
    double long_fit = std::max(rem_w, rem_h);

    switch (rule) {
        case GuillotineFitRule::BestAreaFit:
            primary = area_fit;
            secondary = short_fit;
            break;
        case GuillotineFitRule::BestShortSideFit:
            primary = short_fit;
            secondary = long_fit;
            break;
        case GuillotineFitRule::BestLongSideFit:
            primary = long_fit;
            secondary = short_fit;
            break;
        case GuillotineFitRule::BottomLeft:
            primary = free_rect.y;
            secondary = free_rect.x;
            break;
    }
}

bool choose_horizontal_first(
    const Rect& free_rect,
    double pw,
    double ph,
    double kerf,
    GuillotineSplitRule split_rule
) {
    double rw = std::max(0.0, free_rect.w - pw - kerf);
    double rh = std::max(0.0, free_rect.h - ph - kerf);

    // If horizontal-first:
    //   Right of placed part: (rw, ph)
    //   Top full-width band:  (free_rect.w, rh)
    double h_max_area = std::max(rw * ph, free_rect.w * rh);

    // If vertical-first:
    //   Right full-height band: (rw, free_rect.h)
    //   Top of placed part:     (pw, rh)
    double v_max_area = std::max(rw * free_rect.h, pw * rh);

    switch (split_rule) {
        case GuillotineSplitRule::MaximizeLargestRemainder:
            if (std::fabs(h_max_area - v_max_area) > kEps) {
                return h_max_area >= v_max_area;
            }
            return rw < rh;
        case GuillotineSplitRule::ShorterLeftoverAxis:
            return rw <= rh;
        case GuillotineSplitRule::LongerLeftoverAxis:
            return rw > rh;
    }
    return h_max_area >= v_max_area;
}

bool is_reusable_rect(double w, double h, double min_w, double min_h) {
    return (w + kEps >= min_w && h + kEps >= min_h) ||
           (w + kEps >= min_h && h + kEps >= min_w);
}

} // namespace

PackResult pack_guillotine_board(
    const StockBoard& board,
    const MaterialProfile& material,
    const std::vector<PartInstance>& parts,
    const std::vector<std::size_t>& order,
    const SolverConfig& config,
    GuillotineFitRule fit_rule,
    GuillotineSplitRule split_rule
) {
    PackResult result;
    BoardLayout& layout = result.layout;
    layout.board_id = board.id;
    layout.board_type = board.type;
    layout.material_id = material.id;
    layout.material_name = material.name;
    layout.width_mm = board.width_mm;
    layout.height_mm = board.height_mm;
    layout.age_days = board.age_days;
    layout.location_tag = board.location_tag;

    std::vector<Rect> free_rects;
    if (board.width_mm > kEps && board.height_mm > kEps) {
        free_rects.push_back(Rect{0.0, 0.0, board.width_mm, board.height_mm});
    }

    const double kerf = std::max(0.0, config.kerf_mm);
    int step_counter = 0;
    int cut_order = 0;

    for (std::size_t part_idx : order) {
        const PartInstance& part = parts[part_idx];
        int best_rect_idx = -1;
        bool best_rotated = false;
        double best_w = 0.0;
        double best_h = 0.0;
        double best_p = std::numeric_limits<double>::max();
        double best_s = std::numeric_limits<double>::max();

        for (std::size_t ri = 0; ri < free_rects.size(); ++ri) {
            const Rect& r = free_rects[ri];

            // Try normal orientation
            if (part.w <= r.w + kEps && part.h <= r.h + kEps) {
                double p = 0.0, s = 0.0;
                score_fit(r, part.w, part.h, fit_rule, p, s);
                if (p < best_p - kEps || (std::fabs(p - best_p) <= kEps && s < best_s - kEps)) {
                    best_p = p;
                    best_s = s;
                    best_rect_idx = static_cast<int>(ri);
                    best_rotated = false;
                    best_w = part.w;
                    best_h = part.h;
                }
            }

            // Try 90-degree rotation only when grain is unlocked and dimensions differ
            if (!part.grain_locked && std::fabs(part.w - part.h) > kEps) {
                if (part.h <= r.w + kEps && part.w <= r.h + kEps) {
                    double p = 0.0, s = 0.0;
                    score_fit(r, part.h, part.w, fit_rule, p, s);
                    if (p < best_p - kEps || (std::fabs(p - best_p) <= kEps && s < best_s - kEps)) {
                        best_p = p;
                        best_s = s;
                        best_rect_idx = static_cast<int>(ri);
                        best_rotated = true;
                        best_w = part.h;
                        best_h = part.w;
                    }
                }
            }
        }

        if (best_rect_idx < 0) {
            result.unplaced_indices.push_back(part_idx);
            continue;
        }

        Rect r = free_rects[static_cast<std::size_t>(best_rect_idx)];
        free_rects.erase(free_rects.begin() + best_rect_idx);

        ++cut_order;
        PlacedPart placed;
        placed.part_id = part.part_id;
        placed.label = part.label;
        placed.instance_index = part.instance_index;
        placed.x = r.x;
        placed.y = r.y;
        placed.w = best_w;
        placed.h = best_h;
        placed.rotated = best_rotated;
        placed.grain_locked = part.grain_locked;
        placed.cut_order = cut_order;

        // Guillotine split with exact kerf deduction and edge-to-edge cut recording
        bool horiz_first = choose_horizontal_first(r, best_w, best_h, kerf, split_rule);
        double rem_w_raw = r.w - best_w;
        double rem_h_raw = r.h - best_h;

        if (horiz_first) {
            if (rem_h_raw > 0.5) {
                ++step_counter;
                double cut_y = r.y + best_h + std::min(rem_h_raw, kerf) * 0.5;
                CutStep cs;
                cs.step_number = step_counter;
                cs.is_vertical = false;
                cs.x1 = r.x;
                cs.y1 = cut_y;
                cs.x2 = r.x + r.w;
                cs.y2 = cut_y;
                cs.kerf_mm = kerf;
                cs.description = "Rip cut horizontal at Y=" + fmt_mm(r.y + best_h) + " mm (span " + fmt_mm(r.w) + " mm)";
                layout.cut_steps.push_back(std::move(cs));

                double top_y = r.y + best_h + kerf;
                double top_h = r.y + r.h - top_y;
                if (top_h > 1.0 && r.w > 1.0) {
                    free_rects.push_back(Rect{r.x, top_y, r.w, top_h});
                }
            }
            if (rem_w_raw > 0.5) {
                ++step_counter;
                double cut_x = r.x + best_w + std::min(rem_w_raw, kerf) * 0.5;
                CutStep cs;
                cs.step_number = step_counter;
                cs.is_vertical = true;
                cs.x1 = cut_x;
                cs.y1 = r.y;
                cs.x2 = cut_x;
                cs.y2 = r.y + best_h;
                cs.kerf_mm = kerf;
                cs.description = "Cross cut vertical at X=" + fmt_mm(r.x + best_w) + " mm (release " + part.label + ")";
                layout.cut_steps.push_back(std::move(cs));

                double right_x = r.x + best_w + kerf;
                double right_w = r.x + r.w - right_x;
                if (right_w > 1.0 && best_h > 1.0) {
                    free_rects.push_back(Rect{right_x, r.y, right_w, best_h});
                }
            }
        } else {
            if (rem_w_raw > 0.5) {
                ++step_counter;
                double cut_x = r.x + best_w + std::min(rem_w_raw, kerf) * 0.5;
                CutStep cs;
                cs.step_number = step_counter;
                cs.is_vertical = true;
                cs.x1 = cut_x;
                cs.y1 = r.y;
                cs.x2 = cut_x;
                cs.y2 = r.y + r.h;
                cs.kerf_mm = kerf;
                cs.description = "Rip cut vertical at X=" + fmt_mm(r.x + best_w) + " mm (span " + fmt_mm(r.h) + " mm)";
                layout.cut_steps.push_back(std::move(cs));

                double right_x = r.x + best_w + kerf;
                double right_w = r.x + r.w - right_x;
                if (right_w > 1.0 && r.h > 1.0) {
                    free_rects.push_back(Rect{right_x, r.y, right_w, r.h});
                }
            }
            if (rem_h_raw > 0.5) {
                ++step_counter;
                double cut_y = r.y + best_h + std::min(rem_h_raw, kerf) * 0.5;
                CutStep cs;
                cs.step_number = step_counter;
                cs.is_vertical = false;
                cs.x1 = r.x;
                cs.y1 = cut_y;
                cs.x2 = r.x + best_w;
                cs.y2 = cut_y;
                cs.kerf_mm = kerf;
                cs.description = "Cross cut horizontal at Y=" + fmt_mm(r.y + best_h) + " mm (release " + part.label + ")";
                layout.cut_steps.push_back(std::move(cs));

                double top_y = r.y + best_h + kerf;
                double top_h = r.y + r.h - top_y;
                if (top_h > 1.0 && best_w > 1.0) {
                    free_rects.push_back(Rect{r.x, top_y, best_w, top_h});
                }
            }
        }

        placed.released_at_step = step_counter;
        layout.placements.push_back(std::move(placed));
    }

    // Collect disjoint leftovers directly from remaining guillotine free rectangles
    double parts_area_mm2 = 0.0;
    for (const auto& p : layout.placements) {
        parts_area_mm2 += p.w * p.h;
    }

    const double full_sheet_area_mm2 = material.default_sheet_w_mm * material.default_sheet_h_mm;
    const double min_slab_side = std::min(material.default_sheet_w_mm, material.default_sheet_h_mm) * 0.25;
    double reusable_area_mm2 = 0.0;
    double kept_slab_area_mm2 = 0.0;
    double clutter_area_mm2 = 0.0;
    std::sort(free_rects.begin(), free_rects.end(), [](const Rect& a, const Rect& b) {
        return a.w * a.h > b.w * b.h;
    });

    for (const auto& fr : free_rects) {
        if (fr.w <= 1.0 || fr.h <= 1.0) continue;
        LeftoverRect lo;
        lo.x = fr.x;
        lo.y = fr.y;
        lo.w = fr.w;
        lo.h = fr.h;
        lo.reusable = is_reusable_rect(fr.w, fr.h, config.min_remnant_w_mm, config.min_remnant_h_mm);
        lo.baseline_kept_slab = lo.reusable &&
                                ((lo.w * lo.h) >= 0.24 * full_sheet_area_mm2) &&
                                (std::min(lo.w, lo.h) >= min_slab_side);
        if (lo.reusable) {
            double a = lo.w * lo.h;
            reusable_area_mm2 += a;
            if (lo.baseline_kept_slab) {
                kept_slab_area_mm2 += a;
            } else {
                clutter_area_mm2 += a;
            }
        }
        layout.leftovers.push_back(std::move(lo));
    }

    const double board_area_m2 = (board.width_mm * board.height_mm) / 1e6;
    layout.used_parts_area_m2 = parts_area_mm2 / 1e6;
    layout.reusable_remnant_area_m2 = reusable_area_mm2 / 1e6;
    layout.baseline_kept_slab_area_m2 = kept_slab_area_mm2 / 1e6;
    layout.untracked_clutter_area_m2 = clutter_area_mm2 / 1e6;
    layout.kerf_and_scrap_area_m2 = std::max(0.0, board_area_m2 - layout.used_parts_area_m2 - layout.reusable_remnant_area_m2);
    if (board_area_m2 > kEps) {
        layout.utilization_pct = (layout.used_parts_area_m2 / board_area_m2) * 100.0;
        layout.effective_yield_pct = ((layout.used_parts_area_m2 + layout.reusable_remnant_area_m2) / board_area_m2) * 100.0;
    }

    return result;
}

} // namespace cutzero
