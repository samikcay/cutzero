#include "maxrects.hpp"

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

bool is_contained_in(const Rect& a, const Rect& b) {
    return a.x >= b.x - kEps &&
           a.y >= b.y - kEps &&
           a.x + a.w <= b.x + b.w + kEps &&
           a.y + a.h <= b.y + b.h + kEps;
}

bool intersects(const Rect& a, const Rect& b) {
    return a.x < b.x + b.w - kEps &&
           a.x + a.w > b.x + kEps &&
           a.y < b.y + b.h - kEps &&
           a.y + a.h > b.y + kEps;
}

double common_interval_length(double a1, double a2, double b1, double b2) {
    if (a2 < b1 || b2 < a1) return 0.0;
    return std::min(a2, b2) - std::max(a1, b1);
}

double contact_point_score(
    double x,
    double y,
    double w,
    double h,
    double board_w,
    double board_h,
    const std::vector<Rect>& used
) {
    double score = 0.0;
    if (std::fabs(x) < kEps || std::fabs(x + w - board_w) < kEps) score += h;
    if (std::fabs(y) < kEps || std::fabs(y + h - board_h) < kEps) score += w;
    for (const auto& u : used) {
        if (std::fabs(u.x - (x + w)) < 1.0 || std::fabs(u.x + u.w - x) < 1.0) {
            score += common_interval_length(u.y, u.y + u.h, y, y + h);
        }
        if (std::fabs(u.y - (y + h)) < 1.0 || std::fabs(u.y + u.h - y) < 1.0) {
            score += common_interval_length(u.x, u.x + u.w, x, x + w);
        }
    }
    return score;
}

void split_free_rect(std::vector<Rect>& out_free, const Rect& free_node, const Rect& used_node) {
    if (!intersects(free_node, used_node)) {
        out_free.push_back(free_node);
        return;
    }

    if (used_node.x < free_node.x + free_node.w - kEps && used_node.x + used_node.w > free_node.x + kEps) {
        // Above used_node
        if (used_node.y > free_node.y + kEps && used_node.y < free_node.y + free_node.h - kEps) {
            out_free.push_back(Rect{free_node.x, free_node.y, free_node.w, used_node.y - free_node.y});
        }
        // Below used_node
        if (used_node.y + used_node.h < free_node.y + free_node.h - kEps) {
            out_free.push_back(Rect{
                free_node.x,
                used_node.y + used_node.h,
                free_node.w,
                free_node.y + free_node.h - (used_node.y + used_node.h)
            });
        }
    }

    if (used_node.y < free_node.y + free_node.h - kEps && used_node.y + used_node.h > free_node.y + kEps) {
        // Left of used_node
        if (used_node.x > free_node.x + kEps && used_node.x < free_node.x + free_node.w - kEps) {
            out_free.push_back(Rect{free_node.x, free_node.y, used_node.x - free_node.x, free_node.h});
        }
        // Right of used_node
        if (used_node.x + used_node.w < free_node.x + free_node.w - kEps) {
            out_free.push_back(Rect{
                used_node.x + used_node.w,
                free_node.y,
                free_node.x + free_node.w - (used_node.x + used_node.w),
                free_node.h
            });
        }
    }
}

void prune_free_list(std::vector<Rect>& free_rects) {
    // Drop degenerate tiny slivers
    free_rects.erase(
        std::remove_if(free_rects.begin(), free_rects.end(), [](const Rect& r) {
            return r.w <= 1.0 || r.h <= 1.0;
        }),
        free_rects.end()
    );

    for (std::size_t i = 0; i < free_rects.size(); ++i) {
        for (std::size_t j = i + 1; j < free_rects.size(); ) {
            if (is_contained_in(free_rects[i], free_rects[j])) {
                free_rects.erase(free_rects.begin() + static_cast<std::ptrdiff_t>(i));
                if (i > 0) --i;
                break;
            }
            if (is_contained_in(free_rects[j], free_rects[i])) {
                free_rects.erase(free_rects.begin() + static_cast<std::ptrdiff_t>(j));
            } else {
                ++j;
            }
        }
    }
}

void score_candidate(
    const Rect& fr,
    double pw,
    double ph,
    double board_w,
    double board_h,
    const std::vector<Rect>& used,
    MaxRectsFitRule rule,
    double& primary,
    double& secondary
) {
    double rem_w = fr.w - pw;
    double rem_h = fr.h - ph;
    double short_fit = std::min(rem_w, rem_h);
    double long_fit = std::max(rem_w, rem_h);
    double area_fit = fr.w * fr.h - pw * ph;

    switch (rule) {
        case MaxRectsFitRule::BestShortSideFit:
            primary = short_fit;
            secondary = long_fit;
            break;
        case MaxRectsFitRule::BestAreaFit:
            primary = area_fit;
            secondary = short_fit;
            break;
        case MaxRectsFitRule::BottomLeft:
            primary = fr.y + ph;
            secondary = fr.x;
            break;
        case MaxRectsFitRule::ContactPoint:
            primary = -contact_point_score(fr.x, fr.y, pw, ph, board_w, board_h, used);
            secondary = area_fit;
            break;
    }
}

bool is_reusable_rect(double w, double h, double min_w, double min_h) {
    return (w + kEps >= min_w && h + kEps >= min_h) ||
           (w + kEps >= min_h && h + kEps >= min_w);
}

} // namespace

PackResult pack_maxrects_board(
    const StockBoard& board,
    const MaterialProfile& material,
    const std::vector<PartInstance>& parts,
    const std::vector<std::size_t>& order,
    const SolverConfig& config,
    MaxRectsFitRule fit_rule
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

    const double kerf = std::max(0.0, config.kerf_mm);
    // Exact 4-sided kerf isomorphism: pack virtual (pw + kerf, ph + kerf) rectangles
    // into a virtual (board_w + kerf, board_h + kerf) sheet so every interior gap
    // in all 4 directions is strictly >= kerf_mm while edge parts can flush to board bounds.
    const double virt_w = board.width_mm + kerf;
    const double virt_h = board.height_mm + kerf;

    std::vector<Rect> free_rects;
    std::vector<Rect> used_rects;
    if (board.width_mm > kEps && board.height_mm > kEps) {
        free_rects.push_back(Rect{0.0, 0.0, virt_w, virt_h});
    }

    int cut_order = 0;

    for (std::size_t part_idx : order) {
        const PartInstance& part = parts[part_idx];

        bool found = false;
        double best_p = std::numeric_limits<double>::max();
        double best_s = std::numeric_limits<double>::max();
        double best_x = 0.0, best_y = 0.0, best_w = 0.0, best_h = 0.0;
        bool best_rotated = false;

        auto try_orientation = [&](double pw, double ph, bool rotated) {
            const double vw = pw + kerf;
            const double vh = ph + kerf;
            for (const auto& fr : free_rects) {
                if (vw <= fr.w + kEps && vh <= fr.h + kEps) {
                    double p = 0.0, s = 0.0;
                    score_candidate(fr, vw, vh, virt_w, virt_h, used_rects, fit_rule, p, s);
                    if (!found || p < best_p - kEps || (std::fabs(p - best_p) <= kEps && s < best_s - kEps)) {
                        found = true;
                        best_p = p;
                        best_s = s;
                        best_x = fr.x;
                        best_y = fr.y;
                        best_w = pw;
                        best_h = ph;
                        best_rotated = rotated;
                    }
                }
            }
        };

        try_orientation(part.w, part.h, false);
        if (!part.grain_locked && std::fabs(part.w - part.h) > kEps) {
            try_orientation(part.h, part.w, true);
        }

        if (!found) {
            result.unplaced_indices.push_back(part_idx);
            continue;
        }

        Rect reserved{best_x, best_y, best_w + kerf, best_h + kerf};
        used_rects.push_back(reserved);

        // Split intersecting maximal free rectangles against reserved box
        std::vector<Rect> next_free;
        next_free.reserve(free_rects.size() * 2 + 4);
        for (const auto& fr : free_rects) {
            split_free_rect(next_free, fr, reserved);
        }
        prune_free_list(next_free);
        free_rects = std::move(next_free);

        ++cut_order;
        PlacedPart placed;
        placed.part_id = part.part_id;
        placed.label = part.label;
        placed.instance_index = part.instance_index;
        placed.x = best_x;
        placed.y = best_y;
        placed.w = best_w;
        placed.h = best_h;
        placed.rotated = best_rotated;
        placed.grain_locked = part.grain_locked;
        placed.cut_order = cut_order;
        placed.released_at_step = cut_order;
        layout.placements.push_back(std::move(placed));

        // Emit perimeter toolpath step preview for CNC/laser playback
        CutStep cs;
        cs.step_number = cut_order;
        cs.is_vertical = false;
        cs.x1 = best_x;
        cs.y1 = best_y;
        cs.x2 = best_x + best_w;
        cs.y2 = best_y + best_h;
        cs.kerf_mm = kerf;
        cs.description = "CNC/Laser profile " + part.label + " at (" +
                         fmt_mm(best_x) + ", " + fmt_mm(best_y) + ") mm - " +
                         fmt_mm(best_w) + "x" + fmt_mm(best_h) + " mm";
        layout.cut_steps.push_back(std::move(cs));
    }

    // Greedily extract disjoint reusable remnants from virtual maximal free rectangles
    const double full_sheet_area_mm2 = material.default_sheet_w_mm * material.default_sheet_h_mm;
    const double min_slab_side = std::min(material.default_sheet_w_mm, material.default_sheet_h_mm) * 0.25;
    std::vector<Rect> pool = free_rects;
    double reusable_area_mm2 = 0.0;
    double kept_slab_area_mm2 = 0.0;
    double clutter_area_mm2 = 0.0;

    while (!pool.empty()) {
        std::size_t best_idx = 0;
        double best_area = 0.0;
        bool any_reusable = false;

        for (std::size_t i = 0; i < pool.size(); ++i) {
            const Rect& r = pool[i];
            double real_w = std::min(board.width_mm - r.x, r.w - kerf);
            double real_h = std::min(board.height_mm - r.y, r.h - kerf);
            if (real_w > 1.0 && real_h > 1.0 &&
                is_reusable_rect(real_w, real_h, config.min_remnant_w_mm, config.min_remnant_h_mm)) {
                double a = real_w * real_h;
                if (!any_reusable || a > best_area) {
                    any_reusable = true;
                    best_area = a;
                    best_idx = i;
                }
            }
        }

        if (!any_reusable) break;

        Rect chosen_virt = pool[best_idx];
        double real_w = std::max(0.0, std::min(board.width_mm - chosen_virt.x, chosen_virt.w - kerf));
        double real_h = std::max(0.0, std::min(board.height_mm - chosen_virt.y, chosen_virt.h - kerf));

        LeftoverRect lo;
        lo.x = chosen_virt.x;
        lo.y = chosen_virt.y;
        lo.w = real_w;
        lo.h = real_h;
        lo.reusable = true;
        lo.baseline_kept_slab = ((lo.w * lo.h) >= 0.24 * full_sheet_area_mm2) &&
                                (std::min(lo.w, lo.h) >= min_slab_side);
        double a = lo.w * lo.h;
        reusable_area_mm2 += a;
        if (lo.baseline_kept_slab) {
            kept_slab_area_mm2 += a;
        } else {
            clutter_area_mm2 += a;
        }
        layout.leftovers.push_back(std::move(lo));

        // Clip remaining virtual pool rects against kerf-padded remnant so harvested offcuts stay kerf-separated
        Rect clip_virt{chosen_virt.x, chosen_virt.y, real_w + kerf, real_h + kerf};
        std::vector<Rect> next_pool;
        for (std::size_t i = 0; i < pool.size(); ++i) {
            if (i == best_idx) continue;
            split_free_rect(next_pool, pool[i], clip_virt);
        }
        prune_free_list(next_pool);
        pool = std::move(next_pool);
    }

    // Add a few largest non-reusable regions as visual scrap callouts
    std::sort(pool.begin(), pool.end(), [&](const Rect& a, const Rect& b) {
        double aw = std::max(0.0, a.w - kerf), ah = std::max(0.0, a.h - kerf);
        double bw = std::max(0.0, b.w - kerf), bh = std::max(0.0, b.h - kerf);
        return aw * ah > bw * bh;
    });
    int scrap_added = 0;
    for (const auto& r : pool) {
        double real_w = std::min(board.width_mm - r.x, r.w - kerf);
        double real_h = std::min(board.height_mm - r.y, r.h - kerf);
        if (real_w <= 5.0 || real_h <= 5.0) continue;
        LeftoverRect lo;
        lo.x = r.x;
        lo.y = r.y;
        lo.w = real_w;
        lo.h = real_h;
        lo.reusable = false;
        lo.baseline_kept_slab = false;
        layout.leftovers.push_back(std::move(lo));
        if (++scrap_added >= 16) break;
    }

    double parts_area_mm2 = 0.0;
    for (const auto& p : layout.placements) {
        parts_area_mm2 += p.w * p.h;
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
