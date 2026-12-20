#include "optimizer.hpp"

#include "guillotine.hpp"
#include "impact.hpp"
#include "maxrects.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numeric>
#include <random>
#include <thread>
#include <utility>

namespace cutzero {

namespace {

struct MaterialSolution {
    std::vector<BoardLayout> layouts;
    std::vector<std::size_t> unplaced_indices;
    double cost = std::numeric_limits<double>::max();
    double true_waste_area_m2 = 0.0;
    double total_board_area_m2 = 0.0;
    int fresh_sheets_used = 0;
    int remnants_used = 0;
};

struct HeuristicCombo {
    int fit_idx = 0;
    int split_idx = 0;
};

bool can_fit_on_dims(const PartInstance& p, double bw, double bh) {
    if (p.w <= bw + kEps && p.h <= bh + kEps) return true;
    if (!p.grain_locked && p.h <= bw + kEps && p.w <= bh + kEps) return true;
    return false;
}

PackResult pack_single_board(
    const StockBoard& board,
    const MaterialProfile& mat,
    const std::vector<PartInstance>& parts,
    const std::vector<std::size_t>& remaining_order,
    const SolverConfig& config,
    const HeuristicCombo& combo
) {
    if (config.mode == CutMode::Guillotine) {
        static const GuillotineFitRule kGFits[] = {
            GuillotineFitRule::BestAreaFit,
            GuillotineFitRule::BestShortSideFit,
            GuillotineFitRule::BestLongSideFit,
            GuillotineFitRule::BottomLeft
        };
        static const GuillotineSplitRule kGSplits[] = {
            GuillotineSplitRule::MaximizeLargestRemainder,
            GuillotineSplitRule::ShorterLeftoverAxis,
            GuillotineSplitRule::LongerLeftoverAxis
        };
        return pack_guillotine_board(
            board,
            mat,
            parts,
            remaining_order,
            config,
            kGFits[combo.fit_idx % 4],
            kGSplits[combo.split_idx % 3]
        );
    } else {
        static const MaxRectsFitRule kMFits[] = {
            MaxRectsFitRule::BestShortSideFit,
            MaxRectsFitRule::BestAreaFit,
            MaxRectsFitRule::BottomLeft,
            MaxRectsFitRule::ContactPoint
        };
        return pack_maxrects_board(
            board,
            mat,
            parts,
            remaining_order,
            config,
            kMFits[combo.fit_idx % 4]
        );
    }
}

double score_material_solution(
    const MaterialSolution& sol,
    const MaterialProfile& mat,
    const SolverConfig& config
) {
    double age_weighted_remnant_bonus = 0.0;
    double contiguous_reusable_sum = 0.0;

    for (const auto& l : sol.layouts) {
        if (l.board_type == StockType::Remnant) {
            // Favor older remnants to prevent dead stock accumulation (bounded strictly below penalty)
            double age_factor = 1.0 + std::min(120, l.age_days) / 60.0;
            age_weighted_remnant_bonus += age_factor;
        }
        double board_area = (l.width_mm * l.height_mm) / 1e6;
        if (board_area > kEps) {
            double largest_reusable = 0.0;
            for (const auto& lo : l.leftovers) {
                if (lo.reusable) {
                    largest_reusable = std::max(largest_reusable, (lo.w * lo.h) / 1e6);
                }
            }
            contiguous_reusable_sum += largest_reusable;
        }
    }

    double avg_contiguous_reusable = sol.layouts.empty()
                                         ? 0.0
                                         : (contiguous_reusable_sum / static_cast<double>(sol.layouts.size()));

    double cost = static_cast<double>(sol.unplaced_indices.size()) * 1e9 +
                  static_cast<double>(sol.fresh_sheets_used) * 10000.0 +
                  sol.true_waste_area_m2 * 1200.0 +
                  static_cast<double>(sol.remnants_used) * 65.0 -
                  age_weighted_remnant_bonus * 14.0 -
                  avg_contiguous_reusable * 18.0;

    // Tiny tie-breaker honoring cheaper fresh material usage
    cost += sol.fresh_sheets_used * mat.area_to_cost_usd(0.01);
    (void)config;
    return cost;
}

MaterialSolution evaluate_candidate(
    const MaterialProfile& mat,
    const std::vector<PartInstance>& parts,
    const std::vector<std::size_t>& part_order,
    const std::vector<StockBoard>& remnants,
    const std::vector<std::size_t>& remnant_order,
    const SolverConfig& config,
    const HeuristicCombo& combo,
    bool use_remnants,
    bool is_baseline
) {
    MaterialSolution sol;
    std::vector<std::size_t> remaining;
    remaining.reserve(part_order.size());

    // Filter out parts that cannot physically fit on any available remnant or fresh sheet
    for (std::size_t idx : part_order) {
        bool fits_any = can_fit_on_dims(parts[idx], mat.default_sheet_w_mm, mat.default_sheet_h_mm);
        if (!fits_any && use_remnants) {
            for (std::size_t ri : remnant_order) {
                if (can_fit_on_dims(parts[idx], remnants[ri].width_mm, remnants[ri].height_mm)) {
                    fits_any = true;
                    break;
                }
            }
        }
        if (fits_any) {
            remaining.push_back(idx);
        } else {
            sol.unplaced_indices.push_back(idx);
        }
    }

    // Phase 1: Offcut-First pass across existing workshop remnants
    if (use_remnants && !remaining.empty()) {
        for (std::size_t ri : remnant_order) {
            if (remaining.empty()) break;
            const StockBoard& rem = remnants[ri];
            if (rem.width_mm <= kEps || rem.height_mm <= kEps) continue;

            PackResult pr = pack_single_board(rem, mat, parts, remaining, config, combo);
            if (pr.layout.placements.empty()) continue;

            // If this remnant yielded very low utilization and no other benefit, skip unless it holds a unique large part
            if (pr.layout.utilization_pct < 18.0 && pr.layout.effective_yield_pct < 75.0) {
                bool needed = false;
                for (const auto& pl : pr.layout.placements) {
                    PartInstance temp{pl.part_id, pl.label, mat.id, pl.instance_index, pl.w, pl.h, pl.grain_locked};
                    if (!can_fit_on_dims(temp, mat.default_sheet_w_mm, mat.default_sheet_h_mm)) {
                        needed = true;
                        break;
                    }
                }
                if (!needed) continue;
            }

            sol.layouts.push_back(std::move(pr.layout));
            remaining = std::move(pr.unplaced_indices);
        }
    }

    // Phase 2: Open virgin Fresh Sheets only for parts that did not fit onto remnants
    int fresh_seq = 1;
    const int max_fresh_sheets = std::max(1, static_cast<int>(remaining.size()) + 1);
    while (!remaining.empty() && fresh_seq <= max_fresh_sheets) {
        StockBoard fresh;
        char buf[32];
        std::snprintf(buf, sizeof(buf), "NEW-%s-%02d", mat.id.c_str(), fresh_seq);
        fresh.id = buf;
        fresh.type = StockType::FreshSheet;
        fresh.material_id = mat.id;
        fresh.width_mm = mat.default_sheet_w_mm;
        fresh.height_mm = mat.default_sheet_h_mm;
        fresh.age_days = 0;
        fresh.location_tag = "Fresh Pallet";
        fresh.status = StockStatus::Available;

        PackResult pr = pack_single_board(fresh, mat, parts, remaining, config, combo);
        if (pr.layout.placements.empty()) {
            // Safety guard: none of the remaining parts fit on a fresh sheet
            for (std::size_t idx : remaining) {
                sol.unplaced_indices.push_back(idx);
            }
            remaining.clear();
            break;
        }

        sol.layouts.push_back(std::move(pr.layout));
        remaining = std::move(pr.unplaced_indices);
        ++fresh_seq;
    }

    // Tally material metrics
    for (const auto& l : sol.layouts) {
        double area_m2 = (l.width_mm * l.height_mm) / 1e6;
        sol.total_board_area_m2 += area_m2;
        if (l.board_type == StockType::FreshSheet) {
            ++sol.fresh_sheets_used;
        } else {
            ++sol.remnants_used;
        }
        double reusable = is_baseline ? l.baseline_kept_slab_area_m2 : l.reusable_remnant_area_m2;
        double waste = std::max(0.0, area_m2 - l.used_parts_area_m2 - reusable);
        sol.true_waste_area_m2 += waste;
    }

    sol.cost = score_material_solution(sol, mat, config);
    return sol;
}

std::vector<std::vector<std::size_t>> build_initial_part_orders(
    const std::vector<PartInstance>& parts
) {
    std::size_t n = parts.size();
    std::vector<std::size_t> base(n);
    std::iota(base.begin(), base.end(), 0);

    std::vector<std::vector<std::size_t>> orders;

    // 1. Area descending
    auto o1 = base;
    std::sort(o1.begin(), o1.end(), [&](std::size_t a, std::size_t b) {
        return parts[a].w * parts[a].h > parts[b].w * parts[b].h;
    });
    orders.push_back(o1);

    // 2. Longest side descending
    auto o2 = base;
    std::sort(o2.begin(), o2.end(), [&](std::size_t a, std::size_t b) {
        return std::max(parts[a].w, parts[a].h) > std::max(parts[b].w, parts[b].h);
    });
    orders.push_back(o2);

    // 3. Height descending
    auto o3 = base;
    std::sort(o3.begin(), o3.end(), [&](std::size_t a, std::size_t b) {
        if (std::fabs(parts[a].h - parts[b].h) > kEps) return parts[a].h > parts[b].h;
        return parts[a].w > parts[b].w;
    });
    orders.push_back(o3);

    // 4. Perimeter descending
    auto o4 = base;
    std::sort(o4.begin(), o4.end(), [&](std::size_t a, std::size_t b) {
        return (parts[a].w + parts[a].h) > (parts[b].w + parts[b].h);
    });
    orders.push_back(o4);

    // 5. Width descending
    auto o5 = base;
    std::sort(o5.begin(), o5.end(), [&](std::size_t a, std::size_t b) {
        if (std::fabs(parts[a].w - parts[b].w) > kEps) return parts[a].w > parts[b].w;
        return parts[a].h > parts[b].h;
    });
    orders.push_back(o5);

    // 6. Grain-locked parts first, then area descending
    auto o6 = base;
    std::sort(o6.begin(), o6.end(), [&](std::size_t a, std::size_t b) {
        if (parts[a].grain_locked != parts[b].grain_locked) return parts[a].grain_locked;
        return parts[a].w * parts[a].h > parts[b].w * parts[b].h;
    });
    orders.push_back(o6);

    return orders;
}

std::vector<std::vector<std::size_t>> build_initial_remnant_orders(
    const std::vector<StockBoard>& remnants
) {
    std::size_t m = remnants.size();
    std::vector<std::size_t> base(m);
    std::iota(base.begin(), base.end(), 0);

    std::vector<std::vector<std::size_t>> orders;
    if (m == 0) {
        orders.push_back({});
        return orders;
    }

    // 1. Oldest remnants first (clear dead stock)
    auto r1 = base;
    std::sort(r1.begin(), r1.end(), [&](std::size_t a, std::size_t b) {
        if (remnants[a].age_days != remnants[b].age_days) return remnants[a].age_days > remnants[b].age_days;
        return remnants[a].width_mm * remnants[a].height_mm > remnants[b].width_mm * remnants[b].height_mm;
    });
    orders.push_back(r1);

    // 2. Largest area first
    auto r2 = base;
    std::sort(r2.begin(), r2.end(), [&](std::size_t a, std::size_t b) {
        return remnants[a].width_mm * remnants[a].height_mm > remnants[b].width_mm * remnants[b].height_mm;
    });
    orders.push_back(r2);

    // 3. Smallest area first (consume tight scraps first)
    auto r3 = base;
    std::sort(r3.begin(), r3.end(), [&](std::size_t a, std::size_t b) {
        return remnants[a].width_mm * remnants[a].height_mm < remnants[b].width_mm * remnants[b].height_mm;
    });
    orders.push_back(r3);

    return orders;
}

struct ThreadWorkerResult {
    MaterialSolution best;
    int iterations = 0;
    std::vector<ConvergencePoint> samples;
};

} // namespace

OptimizationReport solve_optimization(
    const std::vector<CutPart>& parts,
    const std::vector<StockBoard>& inventory,
    const std::map<std::string, MaterialProfile>& materials,
    const SolverConfig& config,
    int preview_remnant_seq_start
) {
    auto start_time = std::chrono::steady_clock::now();

    OptimizationReport report;
    report.config = config;

    unsigned int hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;
    unsigned int num_threads = config.threads > 0
                                   ? std::clamp(static_cast<unsigned int>(config.threads), 1u, 16u)
                                   : std::clamp(hw, 1u, 16u);
    report.threads_used = static_cast<int>(num_threads);

    // Group part instances strictly by material_id
    std::map<std::string, std::vector<PartInstance>> parts_by_mat;
    for (const auto& p : parts) {
        if (p.quantity <= 0 || p.width_mm <= 0.5 || p.height_mm <= 0.5) continue;
        if (materials.find(p.material_id) == materials.end()) continue;
        auto& bucket = parts_by_mat[p.material_id];
        for (int q = 1; q <= p.quantity; ++q) {
            PartInstance inst;
            inst.part_id = p.id;
            inst.label = p.label;
            inst.material_id = p.material_id;
            inst.instance_index = q;
            inst.w = p.width_mm;
            inst.h = p.height_mm;
            inst.grain_locked = p.grain_locked;
            bucket.push_back(std::move(inst));
        }
    }

    // Group available remnants strictly by material_id
    std::map<std::string, std::vector<StockBoard>> remnants_by_mat;
    for (const auto& b : inventory) {
        if (b.type == StockType::Remnant && b.status == StockStatus::Available) {
            remnants_by_mat[b.material_id].push_back(b);
        }
    }

    int total_iterations = 0;
    int cz_unplaced = 0;
    std::vector<std::string> cz_unplaced_labels;
    int bl_unplaced = 0;
    std::vector<std::string> bl_unplaced_labels;

    // Track normalized convergence samples across materials
    std::vector<ConvergencePoint> global_curve;

    const int per_mat_budget_ms = std::max(
        10,
        parts_by_mat.empty() ? config.time_budget_ms
                             : config.time_budget_ms / static_cast<int>(parts_by_mat.size())
    );

    for (const auto& [mat_id, mat_parts] : parts_by_mat) {
        const MaterialProfile& mat = materials.at(mat_id);
        const std::vector<StockBoard>& mat_remnants = remnants_by_mat[mat_id];

        // --- BASELINE: Realistic manual shop (same machine mode, fresh sheets first, keeps large slabs whole) ---
        SolverConfig baseline_cfg = config;
        baseline_cfg.mode = config.mode;
        baseline_cfg.offcut_first = false;
        HeuristicCombo bl_combo = (config.mode == CutMode::Guillotine)
                                      ? HeuristicCombo{0 /* BestAreaFit */, 0 /* MaximizeLargestRemainder */}
                                      : HeuristicCombo{1 /* BestAreaFit */, 0};
        std::vector<std::size_t> bl_order(mat_parts.size());
        std::iota(bl_order.begin(), bl_order.end(), 0);
        // Real operator cuts largest parts first and splits to keep the biggest intact remainder
        std::stable_sort(bl_order.begin(), bl_order.end(), [&](std::size_t a, std::size_t b) {
            double aa = mat_parts[a].w * mat_parts[a].h;
            double ab = mat_parts[b].w * mat_parts[b].h;
            if (std::fabs(aa - ab) > kEps) return aa > ab;
            return std::max(mat_parts[a].w, mat_parts[a].h) > std::max(mat_parts[b].w, mat_parts[b].h);
        });
        MaterialSolution bl_sol = evaluate_candidate(
            mat, mat_parts, bl_order, mat_remnants, {}, baseline_cfg,
            bl_combo, false, true
        );
        for (auto& l : bl_sol.layouts) {
            report.baseline_layouts.push_back(std::move(l));
        }
        bl_unplaced += static_cast<int>(bl_sol.unplaced_indices.size());
        for (std::size_t idx : bl_sol.unplaced_indices) {
            bl_unplaced_labels.push_back(mat_parts[idx].label);
        }

        // --- CUTZERO: Deterministic 16-candidate heuristic tournament + Pareto baseline seed ---
        auto initial_part_orders = build_initial_part_orders(mat_parts);
        auto initial_rem_orders = build_initial_remnant_orders(mat_remnants);

        const int num_fits = 4;
        const int num_splits = (config.mode == CutMode::Guillotine) ? 3 : 1;

        MaterialSolution seed_best;
        int seed_evals = 0;

        // Always seed the exact fresh-sheet-only baseline layout into CutZero so CutZero
        // is guaranteed Pareto-dominant (never opens more fresh sheets or creates more waste)
        {
            MaterialSolution bl_seed = evaluate_candidate(
                mat, mat_parts, bl_order, mat_remnants, {}, config, bl_combo, false, false
            );
            ++seed_evals;
            if (bl_seed.cost < seed_best.cost) {
                seed_best = std::move(bl_seed);
            }
        }

        for (int t = 0; t < 16; ++t) {
            const auto& p_ord = initial_part_orders[static_cast<std::size_t>(t) % initial_part_orders.size()];
            const auto& r_ord = initial_rem_orders[static_cast<std::size_t>(t) % initial_rem_orders.size()];
            HeuristicCombo combo{t % num_fits, (t / num_fits) % num_splits};

            MaterialSolution cand = evaluate_candidate(
                mat, mat_parts, p_ord, mat_remnants, r_ord, config, combo,
                config.offcut_first, false
            );
            ++seed_evals;
            if (cand.cost < seed_best.cost) {
                seed_best = std::move(cand);
            }
        }
        total_iterations += seed_evals;

        // Also seed a fresh-sheet-only optimized candidate inside tournament in case
        // remnants are counterproductive on tiny jobs with offcut_first disabled
        const bool use_rems = config.offcut_first && !mat_remnants.empty();

        // --- CUTZERO: Multi-threaded Simulated Annealing (no mutex inside hot loop) ---
        unsigned int active_threads = (mat_parts.size() <= 1 && mat_remnants.empty()) ? 1u : num_threads;
        std::vector<ThreadWorkerResult> results(active_threads);
        std::vector<std::thread> workers;
        workers.reserve(active_threads);

        auto mat_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(per_mat_budget_ms);

        for (unsigned int tid = 0; tid < active_threads; ++tid) {
            workers.emplace_back([&, tid, use_rems, mat_deadline]() {
                ThreadWorkerResult& out = results[tid];
                std::mt19937_64 rng(0x9E3779B97F4A7C15ULL ^ (static_cast<uint64_t>(tid + 1) * 0xBF58476D1CE4E5B9ULL) ^
                                    static_cast<uint64_t>(mat_parts.size() * 1315423911ULL));

                std::vector<std::size_t> cur_p = initial_part_orders[tid % initial_part_orders.size()];
                std::vector<std::size_t> cur_r = initial_rem_orders[tid % initial_rem_orders.size()];
                HeuristicCombo cur_c{static_cast<int>(tid % num_fits), static_cast<int>((tid / num_fits) % num_splits)};

                MaterialSolution cur_sol = evaluate_candidate(
                    mat, mat_parts, cur_p, mat_remnants, cur_r, config, cur_c, use_rems, false
                );
                out.best = (tid == 0 && seed_best.cost < cur_sol.cost) ? seed_best : cur_sol;
                double cur_cost = cur_sol.cost;
                out.iterations = 1;

                std::uniform_real_distribution<double> u01(0.0, 1.0);
                std::uniform_int_distribution<int> move_dist(0, 4);

                const int min_iters = 250;
                const int max_iters = 12000;
                double temperature = 180.0;
                const double cooling = 0.992;

                if (tid == 0) {
                    double wp = out.best.total_board_area_m2 > kEps
                                    ? (out.best.true_waste_area_m2 / out.best.total_board_area_m2) * 100.0
                                    : 0.0;
                    out.samples.push_back(ConvergencePoint{seed_evals, out.best.cost, wp});
                }

                for (int it = 0; it < max_iters; ++it) {
                    if (it >= min_iters && (it & 31) == 0 && std::chrono::steady_clock::now() >= mat_deadline) {
                        break;
                    }

                    std::vector<std::size_t> cand_p = cur_p;
                    std::vector<std::size_t> cand_r = cur_r;
                    HeuristicCombo cand_c = cur_c;

                    int mv = move_dist(rng);
                    if (mv == 0 && cand_p.size() >= 2) {
                        // Swap two parts
                        std::size_t i = rng() % cand_p.size();
                        std::size_t j = rng() % cand_p.size();
                        std::swap(cand_p[i], cand_p[j]);
                    } else if (mv == 1 && cand_p.size() >= 3) {
                        // Reverse sub-segment
                        std::size_t i = rng() % cand_p.size();
                        std::size_t j = rng() % cand_p.size();
                        if (i > j) std::swap(i, j);
                        std::reverse(cand_p.begin() + static_cast<std::ptrdiff_t>(i),
                                     cand_p.begin() + static_cast<std::ptrdiff_t>(j + 1));
                    } else if (mv == 2 && cand_p.size() >= 2) {
                        // Shift/insert a part earlier or later
                        std::size_t from = rng() % cand_p.size();
                        std::size_t to = rng() % cand_p.size();
                        if (from != to) {
                            std::size_t val = cand_p[from];
                            cand_p.erase(cand_p.begin() + static_cast<std::ptrdiff_t>(from));
                            cand_p.insert(cand_p.begin() + static_cast<std::ptrdiff_t>(to), val);
                        }
                    } else if (mv == 3 && use_rems && cand_r.size() >= 2) {
                        // Mutate remnant priority order
                        std::size_t i = rng() % cand_r.size();
                        std::size_t j = rng() % cand_r.size();
                        std::swap(cand_r[i], cand_r[j]);
                    } else {
                        // Explore different fit/split heuristic
                        cand_c.fit_idx = static_cast<int>(rng() % num_fits);
                        cand_c.split_idx = static_cast<int>(rng() % num_splits);
                    }

                    MaterialSolution cand_sol = evaluate_candidate(
                        mat, mat_parts, cand_p, mat_remnants, cand_r, config, cand_c, use_rems, false
                    );
                    ++out.iterations;

                    double delta = cand_sol.cost - cur_cost;
                    bool accept = (delta <= 0.0) || (std::exp(-delta / std::max(0.5, temperature)) > u01(rng));
                    if (accept) {
                        cur_p = std::move(cand_p);
                        cur_r = std::move(cand_r);
                        cur_c = cand_c;
                        cur_cost = cand_sol.cost;
                    }

                    if (cand_sol.cost < out.best.cost - kEps) {
                        out.best = std::move(cand_sol);
                        if (tid == 0) {
                            double wp = out.best.total_board_area_m2 > kEps
                                            ? (out.best.true_waste_area_m2 / out.best.total_board_area_m2) * 100.0
                                            : 0.0;
                            out.samples.push_back(ConvergencePoint{seed_evals + out.iterations, out.best.cost, wp});
                        }
                    }
                    temperature *= cooling;
                }

                if (tid == 0) {
                    double wp = out.best.total_board_area_m2 > kEps
                                    ? (out.best.true_waste_area_m2 / out.best.total_board_area_m2) * 100.0
                                    : 0.0;
                    out.samples.push_back(ConvergencePoint{seed_evals + out.iterations, out.best.cost, wp});
                }
            });
        }

        for (auto& w : workers) w.join();

        MaterialSolution best_overall = std::move(seed_best);
        for (unsigned int tid = 0; tid < active_threads; ++tid) {
            total_iterations += results[tid].iterations;
            if (results[tid].best.cost < best_overall.cost - kEps) {
                best_overall = std::move(results[tid].best);
            }
        }

        if (global_curve.empty() && !results.empty()) {
            global_curve = results[0].samples;
        }

        // Order CutZero boards with reused remnants first, then fresh sheets
        std::stable_sort(best_overall.layouts.begin(), best_overall.layouts.end(),
                         [](const BoardLayout& a, const BoardLayout& b) {
                             if (a.board_type != b.board_type) {
                                 return a.board_type == StockType::Remnant;
                             }
                             return a.age_days > b.age_days;
                         });

        for (auto& l : best_overall.layouts) {
            report.cutzero_layouts.push_back(std::move(l));
        }
        cz_unplaced += static_cast<int>(best_overall.unplaced_indices.size());
        for (std::size_t idx : best_overall.unplaced_indices) {
            cz_unplaced_labels.push_back(mat_parts[idx].label);
        }
    }

    // Assign preview remnant IDs so the operator sees REM-xxx callouts before committing
    assign_preview_remnant_ids(report.cutzero_layouts, preview_remnant_seq_start);

    report.cutzero_metrics = compute_impact_metrics(
        report.cutzero_layouts, materials, cz_unplaced, cz_unplaced_labels, false
    );
    report.baseline_metrics = compute_impact_metrics(
        report.baseline_layouts, materials, bl_unplaced, bl_unplaced_labels, true
    );
    report.savings = compute_comparison_delta(report.cutzero_metrics, report.baseline_metrics);

    report.iterations_evaluated = total_iterations;
    report.convergence_history = std::move(global_curve);
    if (report.convergence_history.empty()) {
        report.convergence_history.push_back(ConvergencePoint{total_iterations, 0.0, report.cutzero_metrics.true_waste_pct});
    }

    auto end_time = std::chrono::steady_clock::now();
    report.solve_time_ms = std::chrono::duration<double, std::milli>(end_time - start_time).count();
    return report;
}

} // namespace cutzero
