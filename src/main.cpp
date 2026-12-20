#include "core/guillotine.hpp"
#include "core/impact.hpp"
#include "core/maxrects.hpp"
#include "core/optimizer.hpp"
#include "core/types.hpp"
#include "core/vision.hpp"
#include "data/presets.hpp"
#include "server/http_server.hpp"
#include "server/json.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace cutzero;

namespace {

bool verify_layout_invariants(
    const BoardLayout& layout,
    double kerf_mm,
    const std::vector<CutPart>& src_parts,
    std::string& fail_msg
) {
    // Map original part dims by id for grain-lock validation
    std::map<std::string, CutPart> by_id;
    for (const auto& p : src_parts) by_id[p.id] = p;

    for (std::size_t i = 0; i < layout.placements.size(); ++i) {
        const auto& a = layout.placements[i];

        // 1. Bounds check
        if (a.x < -0.05 || a.y < -0.05 ||
            a.x + a.w > layout.width_mm + 0.05 ||
            a.y + a.h > layout.height_mm + 0.05) {
            fail_msg = "Part " + a.label + " out of bounds on " + layout.board_id;
            return false;
        }

        // 2. Grain lock check
        auto it = by_id.find(a.part_id);
        if (it != by_id.end()) {
            const auto& orig = it->second;
            if (orig.grain_locked) {
                if (a.rotated || std::fabs(a.w - orig.width_mm) > 0.1 || std::fabs(a.h - orig.height_mm) > 0.1) {
                    fail_msg = "Grain-locked part " + a.label + " was rotated on " + layout.board_id;
                    return false;
                }
            }
        }

        // 3. Pairwise non-overlap + kerf clearance check
        for (std::size_t j = i + 1; j < layout.placements.size(); ++j) {
            const auto& b = layout.placements[j];
            bool sep_x = (a.x + a.w + kerf_mm - 0.15 <= b.x) || (b.x + b.w + kerf_mm - 0.15 <= a.x);
            bool sep_y = (a.y + a.h + kerf_mm - 0.15 <= b.y) || (b.y + b.h + kerf_mm - 0.15 <= a.y);
            if (!sep_x && !sep_y) {
                fail_msg = "Overlap or kerf violation between " + a.label + " and " + b.label + " on " + layout.board_id;
                return false;
            }
        }
    }

    // 4. Reusable remnants must not overlap placed parts or each other
    std::vector<Rect> rems;
    for (const auto& lo : layout.leftovers) {
        if (!lo.reusable) continue;
        Rect lr{lo.x, lo.y, lo.w, lo.h};
        if (lr.x < -0.05 || lr.y < -0.05 ||
            lr.x + lr.w > layout.width_mm + 0.05 ||
            lr.y + lr.h > layout.height_mm + 0.05) {
            fail_msg = "Reusable remnant out of bounds on " + layout.board_id;
            return false;
        }
        for (const auto& p : layout.placements) {
            bool sep_x = (lr.x + lr.w <= p.x + 0.2) || (p.x + p.w <= lr.x + 0.2);
            bool sep_y = (lr.y + lr.h <= p.y + 0.2) || (p.y + p.h <= lr.y + 0.2);
            if (!sep_x && !sep_y) {
                fail_msg = "Reusable remnant overlaps placed part " + p.label + " on " + layout.board_id;
                return false;
            }
        }
        for (const auto& prev : rems) {
            bool sep_x = (lr.x + lr.w <= prev.x + 0.2) || (prev.x + prev.w <= lr.x + 0.2);
            bool sep_y = (lr.y + lr.h <= prev.y + 0.2) || (prev.y + prev.h <= lr.y + 0.2);
            if (!sep_x && !sep_y) {
                fail_msg = "Two reusable remnants overlap on " + layout.board_id;
                return false;
            }
        }
        rems.push_back(lr);
    }

    return true;
}

int run_tests() {
    std::cout << "[CutZero Test Suite] Running algorithmic and invariant checks...\n";
    int passed = 0;
    int failed = 0;

    auto check = [&](bool cond, const std::string& name, const std::string& detail = "") {
        if (cond) {
            std::cout << "  [PASS] " << name << "\n";
            ++passed;
        } else {
            std::cout << "  [FAIL] " << name << (detail.empty() ? "" : " -> " + detail) << "\n";
            ++failed;
        }
    };

    auto materials = build_default_materials();
    auto scenarios = build_default_scenarios();

    // Test 1: All 3 presets pass geometric invariants & beat Fresh-Sheet Baseline
    for (const auto& sc : scenarios) {
        SolverConfig cfg = sc.default_config;
        cfg.time_budget_ms = 35;
        auto rep = solve_optimization(sc.parts, sc.remnants, materials, cfg, 1);

        std::string err;
        bool inv_ok = true;
        for (const auto& l : rep.cutzero_layouts) {
            if (!verify_layout_invariants(l, cfg.kerf_mm, sc.parts, err)) {
                inv_ok = false;
                break;
            }
        }
        check(inv_ok, "Preset '" + sc.id + "' invariants (bounds, non-overlap, kerf, grain lock, disjoint remnants)", err);
        check(rep.cutzero_metrics.unplaced_parts_count == 0,
              "Preset '" + sc.id + "' places 100% of cut-list parts");
        check(rep.savings.fresh_sheets_saved >= 1 && rep.savings.waste_reduced_kg > 0.0,
              "Preset '" + sc.id + "' saves virgin sheets and reduces true waste vs realistic Baseline");

        if (sc.id == "cabinetry") {
            const BoardLayout* last_birch = nullptr;
            int birch_sheets = 0;
            for (const auto& l : rep.baseline_layouts) {
                if (l.material_id == "birch18") {
                    last_birch = &l;
                    ++birch_sheets;
                }
            }
            bool slab_ok = false;
            std::string slab_detail = "missing birch baseline board";
            if (last_birch) {
                // Smarter manual shop packs all birch parts onto 2 sheets (instead of wasting a 3rd sheet)
                // and keeps the >=24% large leftover slab intact on the wall pile.
                slab_ok = (birch_sheets == 2) && (last_birch->baseline_kept_slab_area_m2 > 0.7);
                std::ostringstream ds;
                ds << last_birch->board_id << " birch_sheets=" << birch_sheets
                   << " kept_slab=" << last_birch->baseline_kept_slab_area_m2
                   << "m2 cut_steps=" << last_birch->cut_steps.size();
                slab_detail = ds.str();
            }
            check(slab_ok, "Baseline 'cabinetry' packs birch efficiently onto 2 sheets and keeps large remainder slab", slab_detail);
        }

        // Verify strict multi-material isolation
        bool mat_ok = true;
        for (const auto& l : rep.cutzero_layouts) {
            for (const auto& p : l.placements) {
                auto it = std::find_if(sc.parts.begin(), sc.parts.end(), [&](const CutPart& cp) { return cp.id == p.part_id; });
                if (it != sc.parts.end() && it->material_id != l.material_id) mat_ok = false;
            }
        }
        check(mat_ok, "Preset '" + sc.id + "' enforces strict material isolation");
    }

    // --- GROUP 2: Exact Boundary & Kerf Physics ---
    auto verify_cut_lines_non_intrusion = [](const BoardLayout& l, std::string& detail) -> bool {
        for (const auto& cs : l.cut_steps) {
            for (const auto& p : l.placements) {
                if (cs.is_vertical) {
                    bool inside_x = (cs.x1 > p.x + 0.05) && (cs.x1 < p.x + p.w - 0.05);
                    bool overlap_y = (cs.y2 > p.y + 0.05) && (cs.y1 < p.y + p.h - 0.05);
                    if (inside_x && overlap_y) {
                        detail = "Vertical cut #" + std::to_string(cs.step_number) + " cuts into " + p.label;
                        return false;
                    }
                } else {
                    bool inside_y = (cs.y1 > p.y + 0.05) && (cs.y1 < p.y + p.h - 0.05);
                    bool overlap_x = (cs.x2 > p.x + 0.05) && (cs.x1 < p.x + p.w - 0.05);
                    if (inside_y && overlap_x) {
                        detail = "Horizontal cut #" + std::to_string(cs.step_number) + " cuts into " + p.label;
                        return false;
                    }
                }
            }
        }
        return true;
    };

    // 2a. Zero-kerf exact 4x 500x500 on 1000x1000
    for (CutMode mode : {CutMode::Guillotine, CutMode::MaxRects}) {
        MaterialProfile sq{"sq", "Test Square", 10, 500, 10, 1.0, 1000.0, 1000.0, false, "#38bdf8"};
        std::map<std::string, MaterialProfile> sq_map{{"sq", sq}};
        std::vector<CutPart> pts = {{"Q1", "Quad", "sq", 500.0, 500.0, 4, false}};
        SolverConfig cfg{mode, 0.0, 100.0, 100.0, true, 15, 2};
        auto rep = solve_optimization(pts, {}, sq_map, cfg, 1);
        std::string err;
        bool ok = rep.cutzero_layouts.size() == 1 &&
                  std::fabs(rep.cutzero_layouts[0].utilization_pct - 100.0) < 0.01 &&
                  verify_layout_invariants(rep.cutzero_layouts[0], 0.0, pts, err);
        check(ok, std::string("Exact zero-kerf 4x500x500 fits 100% on 1000x1000 (") + cut_mode_to_string(mode) + ")", err);
    }

    // 2b. Kerf = 3.2 forces 4x 500x500 onto 4 separate boards (no kerf under-counting)
    for (CutMode mode : {CutMode::Guillotine, CutMode::MaxRects}) {
        MaterialProfile sq{"sq", "Test Square", 10, 500, 10, 1.0, 1000.0, 1000.0, false, "#38bdf8"};
        std::map<std::string, MaterialProfile> sq_map{{"sq", sq}};
        std::vector<CutPart> pts = {{"Q1", "Quad", "sq", 500.0, 500.0, 4, false}};
        SolverConfig cfg{mode, 3.2, 100.0, 100.0, true, 15, 2};
        auto rep = solve_optimization(pts, {}, sq_map, cfg, 1);
        check(rep.cutzero_layouts.size() == 4,
              std::string("Kerf 3.2mm splits 4x500x500 onto 4 boards (") + cut_mode_to_string(mode) + ")");
    }

    // 2c. 10x 97.12x1000 strips on 1000x1000 with kerf = 3.2 (9 interior kerfs = 28.8mm)
    for (CutMode mode : {CutMode::Guillotine, CutMode::MaxRects}) {
        MaterialProfile sq{"sq", "Test Strips", 10, 500, 10, 1.0, 1000.0, 1000.0, false, "#38bdf8"};
        std::map<std::string, MaterialProfile> sq_map{{"sq", sq}};
        std::vector<CutPart> pts = {{"ST", "Strip", "sq", 97.12, 1000.0, 10, false}};
        SolverConfig cfg{mode, 3.2, 100.0, 100.0, true, 15, 2};
        auto rep = solve_optimization(pts, {}, sq_map, cfg, 1);
        std::string err;
        bool ok = rep.cutzero_layouts.size() == 1 &&
                  rep.cutzero_layouts[0].placements.size() == 10 &&
                  verify_layout_invariants(rep.cutzero_layouts[0], 3.2, pts, err);
        check(ok, std::string("10x 97.12x1000 strips w/ 9 interior 3.2mm kerfs fit 1 board (") + cut_mode_to_string(mode) + ")", err);
    }

    // 2d. MaxRects 4-sided interior kerf clearance stress (kerf = 5.0 mm across 18 mixed parts)
    {
        MaterialProfile mr{"mr", "CNC Test", 10, 500, 20, 1.0, 1200.0, 900.0, false, "#22d3ee"};
        std::map<std::string, MaterialProfile> mr_map{{"mr", mr}};
        std::vector<CutPart> pts = {
            {"A", "Deck", "mr", 380, 260, 2, false},
            {"B", "Side", "mr", 290, 170, 4, false},
            {"C", "Plate", "mr", 210, 140, 4, false},
            {"D", "Gusset", "mr", 130, 110, 8, false}
        };
        std::vector<PartInstance> inst;
        for (const auto& p : pts) for (int q = 1; q <= p.quantity; ++q) inst.push_back({p.id, p.label, p.material_id, q, p.width_mm, p.height_mm, false});
        std::vector<std::size_t> ord(inst.size());
        std::iota(ord.begin(), ord.end(), 0);
        StockBoard b{"MR-1", StockType::FreshSheet, "mr", 1200, 900, 0, "CNC", StockStatus::Available};
        SolverConfig cfg{CutMode::MaxRects, 5.0, 120.0, 120.0, true, 20, 1};
        bool all_ok = true;
        std::string err;
        for (MaxRectsFitRule rule : {MaxRectsFitRule::BestShortSideFit, MaxRectsFitRule::BestAreaFit, MaxRectsFitRule::BottomLeft, MaxRectsFitRule::ContactPoint}) {
            auto pr = pack_maxrects_board(b, mr, inst, ord, cfg, rule);
            if (!verify_layout_invariants(pr.layout, 5.0, pts, err)) { all_ok = false; break; }
            // Check 5.0mm kerf gap between placed parts and harvested reusable remnants too
            for (const auto& lo : pr.layout.leftovers) {
                if (!lo.reusable) continue;
                for (const auto& p : pr.layout.placements) {
                    bool sx = (lo.x + lo.w + 5.0 - 0.15 <= p.x) || (p.x + p.w + 5.0 - 0.15 <= lo.x);
                    bool sy = (lo.y + lo.h + 5.0 - 0.15 <= p.y) || (p.y + p.h + 5.0 - 0.15 <= lo.y);
                    if (!sx && !sy) { all_ok = false; err = "Remnant-to-part kerf < 5mm"; break; }
                }
            }
        }
        check(all_ok, "MaxRects enforces 4-sided 5.0mm kerf across all 4 fit heuristics & remnants", err);
    }

    // 2e. Guillotine thin-trim shave (310mm part in 312mm board with 3.2mm kerf)
    {
        MaterialProfile tt{"tt", "Trim Test", 10, 500, 10, 1.0, 312.0, 312.0, true, "#38bdf8"};
        std::vector<PartInstance> inst = {{"T1", "TrimPart", "tt", 1, 310.0, 310.0, true}};
        StockBoard b{"TT-1", StockType::Remnant, "tt", 312.0, 312.0, 5, "Rack", StockStatus::Available};
        SolverConfig cfg{CutMode::Guillotine, 3.2, 100.0, 100.0, true, 10, 1};
        auto pr = pack_guillotine_board(b, tt, inst, {0}, cfg, GuillotineFitRule::BestAreaFit, GuillotineSplitRule::MaximizeLargestRemainder);
        std::string err;
        bool ok = pr.layout.placements.size() == 1 && verify_cut_lines_non_intrusion(pr.layout, err);
        check(ok, "Guillotine thin-trim shave (310mm in 312mm, kerf 3.2mm) never cuts into part interior", err);
    }

    // 2f. Exact 1:1 remnant match (0 cut steps, 0 fresh sheets)
    {
        std::vector<StockBoard> inv = {{"EXACT-1", StockType::Remnant, "birch18", 600, 400, 12, "Rack", StockStatus::Available}};
        std::vector<CutPart> pts = {{"E1", "Exact", "birch18", 600, 400, 1, true}};
        SolverConfig cfg{CutMode::Guillotine, 3.2, 150, 150, true, 15, 2};
        auto rep = solve_optimization(pts, inv, materials, cfg, 1);
        check(rep.cutzero_metrics.fresh_sheets_used == 0 && rep.cutzero_metrics.remnants_consumed == 1 &&
              rep.cutzero_layouts.size() == 1 && rep.cutzero_layouts[0].cut_steps.empty(),
              "Exact 1:1 remnant match uses 0 fresh sheets and 0 saw cuts");
    }

    // --- GROUP 3: Grain-Lock & Rotation Physics ---
    {
        std::vector<StockBoard> inv = {{"ROT-1", StockType::Remnant, "birch18", 400, 600, 20, "Rack", StockStatus::Available}};
        std::vector<CutPart> locked_pts = {{"GL", "Locked", "birch18", 600, 400, 1, true}};
        std::vector<CutPart> free_pts = {{"GF", "Rotatable", "birch18", 600, 400, 1, false}};
        SolverConfig cfg{CutMode::Guillotine, 3.2, 150, 150, true, 15, 2};
        auto rep_lock = solve_optimization(locked_pts, inv, materials, cfg, 1);
        auto rep_free = solve_optimization(free_pts, inv, materials, cfg, 1);
        check(rep_lock.cutzero_metrics.fresh_sheets_used == 1 && rep_lock.cutzero_metrics.remnants_consumed == 0,
              "Grain-locked 600x400 refuses 400x600 remnant and opens fresh sheet");
        check(rep_free.cutzero_metrics.fresh_sheets_used == 0 && rep_free.cutzero_metrics.remnants_consumed == 1 &&
              rep_free.cutzero_layouts[0].placements[0].rotated,
              "Unlocked 600x400 rotates 90 deg to fit 400x600 remnant (0 fresh sheets)");
    }

    // Oversized part handling
    {
        std::vector<CutPart> bad_parts = {
            {"BIG-1", "Impossible Slab", "acrylic6", 3000.0, 2000.0, 1, false},
            {"OK-1", "Small Bracket", "acrylic6", 200.0, 150.0, 2, false}
        };
        SolverConfig cfg{CutMode::MaxRects, 0.2, 100.0, 100.0, true, 20, 2};
        auto rep = solve_optimization(bad_parts, {}, materials, cfg, 1);
        check(rep.cutzero_metrics.unplaced_parts_count == 1 && rep.cutzero_layouts.size() == 1,
              "Oversized part cleanly flagged without infinite board opening");
    }

    // --- GROUP 4: Economic Pareto & Edge-Input Safety ---
    // 4a. Useless-remnant trap (1 giant part forces fresh sheet + 2 tiny parts fit inside fresh sheet)
    {
        std::vector<StockBoard> trap_inv = {
            {"OLD-1", StockType::Remnant, "birch18", 220, 200, 90, "Dusty Corner", StockStatus::Available},
            {"OLD-2", StockType::Remnant, "birch18", 210, 190, 95, "Dusty Corner", StockStatus::Available}
        };
        std::vector<CutPart> trap_pts = {
            {"HUGE", "Full Table Top", "birch18", 2000, 1000, 1, true},
            {"TINY", "Small Block", "birch18", 180, 150, 2, true}
        };
        SolverConfig cfg{CutMode::Guillotine, 3.2, 160, 160, true, 25, 2};
        auto rep = solve_optimization(trap_pts, trap_inv, materials, cfg, 1);
        check(rep.cutzero_metrics.fresh_sheets_used <= rep.baseline_metrics.fresh_sheets_used &&
              rep.cutzero_metrics.true_waste_kg <= rep.baseline_metrics.true_waste_kg + 1e-3,
              "Useless-remnant trap: CutZero never worse than Baseline on sheets or waste");
    }

    // 4b. offcut_first = false parity across all 3 presets
    for (const auto& sc : scenarios) {
        SolverConfig cfg = sc.default_config;
        cfg.offcut_first = false;
        cfg.time_budget_ms = 20;
        auto rep = solve_optimization(sc.parts, sc.remnants, materials, cfg, 1);
        check(rep.cutzero_metrics.remnants_consumed == 0 &&
              rep.cutzero_metrics.fresh_sheets_used <= rep.baseline_metrics.fresh_sheets_used &&
              rep.cutzero_metrics.true_waste_kg <= rep.baseline_metrics.true_waste_kg + 1e-3,
              "offcut_first=false parity holds on '" + sc.id + "'");
    }

    // 4c. Empty parts, quantity=0, unknown material_id
    {
        std::vector<CutPart> edge_pts = {
            {"Z1", "ZeroQty", "birch18", 300, 200, 0, false},
            {"U1", "BadMat", "unobtanium", 300, 200, 2, false}
        };
        SolverConfig cfg{CutMode::Guillotine, 3.2, 150, 150, true, 15, 2};
        auto rep_empty = solve_optimization({}, {}, materials, cfg, 1);
        auto rep_edge = solve_optimization(edge_pts, {}, materials, cfg, 1);
        check(rep_empty.cutzero_layouts.empty() && std::isfinite(rep_empty.cutzero_metrics.true_waste_pct) &&
              rep_edge.cutzero_layouts.empty() && std::isfinite(rep_edge.cutzero_metrics.true_waste_pct),
              "Empty, zero-qty, and unknown-material inputs return clean finite results");
    }

    // 4d. 6-material simultaneous job isolation
    {
        std::vector<CutPart> six_pts = {
            {"M1", "Birch", "birch18", 400, 300, 1, true},
            {"M2", "MDF", "mdf18", 400, 300, 1, false},
            {"M3", "Acrylic", "acrylic6", 300, 200, 1, false},
            {"M4", "Alu", "alu2", 400, 300, 1, false},
            {"M5", "Steel", "steel15", 400, 300, 1, false},
            {"M6", "Cardboard", "cardboard7", 400, 300, 1, true}
        };
        SolverConfig cfg{CutMode::Guillotine, 2.0, 150, 150, true, 25, 2};
        auto rep = solve_optimization(six_pts, {}, materials, cfg, 1);
        check(rep.cutzero_layouts.size() == 6 && rep.cutzero_metrics.unplaced_parts_count == 0,
              "6-material simultaneous order isolates each material onto its own stock");
    }

    // --- GROUP 5: 200-Trial Randomized Property-Based Fuzz Suite ---
    {
        std::mt19937_64 fuzz_rng(0xC072E202026ULL);
        std::uniform_real_distribution<double> kerf_dist(0.0, 6.5);
        std::uniform_int_distribution<int> n_parts_dist(1, 10);
        std::uniform_int_distribution<int> n_rems_dist(0, 6);
        std::uniform_int_distribution<int> qty_dist(1, 4);
        std::uniform_real_distribution<double> side_dist(40.0, 950.0);
        std::uniform_int_distribution<int> coin(0, 1);

        int fuzz_ok = 0;
        std::string first_fail;
        for (int trial = 0; trial < 200; ++trial) {
            CutMode mode = (trial < 100) ? CutMode::Guillotine : CutMode::MaxRects;
            double kerf = std::round(kerf_dist(fuzz_rng) * 10.0) / 10.0;
            std::string mat_id = (trial % 3 == 0) ? "birch18" : ((trial % 3 == 1) ? "acrylic6" : "alu2");
            const auto& mat = materials.at(mat_id);

            std::vector<StockBoard> inv;
            int nr = n_rems_dist(fuzz_rng);
            for (int r = 0; r < nr; ++r) {
                inv.push_back(StockBoard{
                    "FZ-R" + std::to_string(r), StockType::Remnant, mat_id,
                    std::round(std::uniform_real_distribution<double>(160.0, mat.default_sheet_w_mm * 0.85)(fuzz_rng)),
                    std::round(std::uniform_real_distribution<double>(160.0, mat.default_sheet_h_mm * 0.85)(fuzz_rng)),
                    (trial + r * 7) % 120, "Fuzz Rack", StockStatus::Available
                });
            }

            std::vector<CutPart> pts;
            int np = n_parts_dist(fuzz_rng);
            for (int i = 0; i < np; ++i) {
                double w = (i == 0 && trial % 10 == 0) ? std::min(mat.default_sheet_w_mm - 20.0, 2400.0) : std::round(side_dist(fuzz_rng));
                double h = (i == 0 && trial % 10 == 0) ? 40.0 : std::round(std::min(side_dist(fuzz_rng), mat.default_sheet_h_mm * 0.65));
                pts.push_back(CutPart{"FZ-P" + std::to_string(i), "F" + std::to_string(i), mat_id, w, h, qty_dist(fuzz_rng), coin(fuzz_rng) == 1});
            }

            SolverConfig cfg{mode, kerf, 120.0, 120.0, true, 10, 2};
            auto rep = solve_optimization(pts, inv, materials, cfg, 1);

            bool ok = true;
            std::string err;
            for (const auto& l : rep.cutzero_layouts) {
                if (!verify_layout_invariants(l, kerf, pts, err)) { ok = false; break; }
                if (mode == CutMode::Guillotine && !verify_cut_lines_non_intrusion(l, err)) { ok = false; break; }
                double board_area = (l.width_mm * l.height_mm) / 1e6;
                double sum = l.used_parts_area_m2 + l.reusable_remnant_area_m2 + l.kerf_and_scrap_area_m2;
                if (std::fabs(sum - board_area) > 0.005 || !std::isfinite(sum)) {
                    ok = false; err = "Area conservation failed"; break;
                }
            }
            if (ok && rep.cutzero_metrics.fresh_sheets_used > rep.baseline_metrics.fresh_sheets_used) {
                ok = false; err = "CutZero used more fresh sheets than Baseline";
            }
            if (ok && !std::isfinite(rep.cutzero_metrics.true_waste_pct)) {
                ok = false; err = "Non-finite waste pct";
            }
            if (ok) ++fuzz_ok;
            else if (first_fail.empty()) first_fail = "trial " + std::to_string(trial) + ": " + err;
        }
        check(fuzz_ok == 200, "200-trial randomized property-based fuzz suite (100 Guillotine + 100 MaxRects)",
              std::to_string(fuzz_ok) + "/200 passed" + (first_fail.empty() ? "" : " | " + first_fail));
    }

    // --- GROUP 6: Adversarial Vision Homography, Parser & JSON Fuzzing ---
    {
        const double H[3][3] = {
            { 1.15,  0.22, 120.0},
            {-0.11,  0.98, 160.0},
            { 0.00028, 0.00042, 1.0}
        };
        auto project = [&](double X, double Y) -> Point2D {
            double denom = H[2][0] * X + H[2][1] * Y + H[2][2];
            return Point2D{
                (H[0][0] * X + H[0][1] * Y + H[0][2]) / denom,
                (H[1][0] * X + H[1][1] * Y + H[1][2]) / denom
            };
        };
        std::array<Point2D, 4> ref_cw = {project(0, 0), project(210, 0), project(210, 297), project(0, 297)};
        std::array<Point2D, 4> ref_ccw = {ref_cw[0], ref_cw[3], ref_cw[2], ref_cw[1]};
        std::array<Point2D, 4> tgt_cw = {project(280, 40), project(920, 40), project(920, 450), project(280, 450)};
        std::array<Point2D, 4> tgt_bowtie = {tgt_cw[0], tgt_cw[2], tgt_cw[1], tgt_cw[3]};

        auto vm_cw = measure_offcut_homography(ref_cw, 210.0, 297.0, tgt_cw);
        auto vm_ccw = measure_offcut_homography(ref_ccw, 210.0, 297.0, tgt_cw);
        auto vm_bt = measure_offcut_homography(ref_cw, 210.0, 297.0, tgt_bowtie);

        auto close640x410 = [](const VisionMeasurementResult& r) {
            return r.ok && std::fabs(r.width_mm - 640.0) < 0.5 && std::fabs(r.height_mm - 410.0) < 0.5;
        };
        check(close640x410(vm_cw) && vm_cw.confidence_pct > 99.0,
              "Homography recovers tilted 640x410mm offcut within <0.5mm (CW)");
        check(close640x410(vm_ccw),
              "Homography canonicalizes counter-clockwise reference corners");
        check(close640x410(vm_bt),
              "Homography canonicalizes crossed bowtie offcut corners");

        // Degenerate / concave / collinear checks
        std::array<Point2D, 4> collinear = {Point2D{10, 10}, Point2D{50, 10}, Point2D{90, 10}, Point2D{130, 10}};
        std::array<Point2D, 4> concave = {Point2D{100, 100}, Point2D{300, 100}, Point2D{180, 180}, Point2D{100, 300}};
        check(!measure_offcut_homography(collinear, 210, 297, tgt_cw).ok &&
              !measure_offcut_homography(ref_cw, 210, 297, concave).ok,
              "Homography safely rejects collinear and concave degenerate quads");

        // Symmetric axis-aligned zero-area bowtie regression test
        std::array<Point2D, 4> sym_ref = {Point2D{100, 100}, Point2D{310, 100}, Point2D{310, 397}, Point2D{100, 397}};
        std::array<Point2D, 4> sym_tgt_bt = {Point2D{350, 100}, Point2D{750, 350}, Point2D{750, 100}, Point2D{350, 350}};
        auto vm_sym_bt = measure_offcut_homography(sym_ref, 210.0, 297.0, sym_tgt_bt);
        check(vm_sym_bt.ok && std::fabs(vm_sym_bt.width_mm - 400.0) < 0.5 && std::fabs(vm_sym_bt.height_mm - 250.0) < 0.5,
              "Homography recovers symmetric zero-area bowtie target quad (400x250mm)");

        // Extreme skewed reference quad causing projective horizon crossing -> affine fallback
        std::array<Point2D, 4> skewed_ref = {Point2D{120, 180}, Point2D{260, 150}, Point2D{215, 290}, Point2D{85, 360}};
        std::array<Point2D, 4> far_tgt = {Point2D{340, 60}, Point2D{760, 55}, Point2D{790, 420}, Point2D{320, 430}};
        auto vm_skew = measure_offcut_homography(skewed_ref, 210.0, 297.0, far_tgt);
        check(vm_skew.ok &&
              std::isfinite(vm_skew.width_mm) && std::isfinite(vm_skew.height_mm) &&
              vm_skew.usable_w_mm >= 10.0 && vm_skew.usable_h_mm >= 10.0 &&
              vm_skew.width_mm <= 12000.0 && vm_skew.height_mm <= 12000.0 &&
              vm_skew.confidence_pct <= 78.0,
              "Homography falls back gracefully to affine when horizon crosses target offcut");
    }

    // Cut-list text / CSV parser hardening
    {
        std::string sample =
            "# comment line\n"
            "4x 600x400 Cabinet Side [grain]\n"
            "Shelf, 800, 320, 3\n"
            "2 * 1100 x 450 Door Panel (rotate)\n"
            "900, 350, 2, NumbersFirstTop\n"
            "3 adet 500mm \xC3\x97 250mm UnicodePart\n"
            "Width, Height, Qty\n";
        auto parsed = parse_cutlist_text(sample, "birch18", false, 1);
        check(parsed.size() == 5 &&
              parsed[0].quantity == 4 && parsed[0].grain_locked &&
              parsed[1].label == "Shelf" && parsed[1].width_mm == 800.0 && parsed[1].quantity == 3 &&
              parsed[2].quantity == 2 && !parsed[2].grain_locked &&
              parsed[3].width_mm == 900.0 && parsed[3].height_mm == 350.0 && parsed[3].quantity == 2 && parsed[3].label == "NumbersFirstTop" &&
              parsed[4].quantity == 3 && parsed[4].width_mm == 500.0 && parsed[4].height_mm == 250.0,
              "Hardened cut-list parser handles numbers-first CSV, mm, Unicode ×, and adet/pcs");
        check(parse_cutlist_text("# only comments\nrandom garbage text\n", "birch18", false, 1).empty(),
              "Hardened cut-list parser returns empty vector on garbage input");
    }

    // JSON roundtrip, NaN guard & adversarial malformed inputs
    {
        JsonValue obj = JsonValue::make_object();
        obj["name"] = "CutZero \"C++20\"";
        obj["val"] = 3.14159;
        obj["bad"] = std::numeric_limits<double>::quiet_NaN();
        obj["inf"] = std::numeric_limits<double>::infinity();
        std::string s = obj.serialize(4);
        JsonValue out;
        std::string err;
        bool ok = JsonValue::parse(s, out, err);
        check(ok && out.get("name").as_string() == "CutZero \"C++20\"" &&
              std::fabs(out.get("val").as_double() - 3.1416) < 1e-3 &&
              out.get("bad").as_double(99.0) == 0.0 &&
              out.get("inf").as_double(99.0) == 0.0,
              "JSON parser/serializer roundtrip and NaN/Inf safety guard", err);

        std::string deep(100, '[');
        deep.append(100, ']');
        JsonValue bad_out;
        std::string bad_err;
        check(!JsonValue::parse(deep, bad_out, bad_err) &&
              !JsonValue::parse("{\"a\":\"unterminated", bad_out, bad_err) &&
              !JsonValue::parse("{\"a\":\"\\z\"}", bad_out, bad_err),
              "JSON parser rejects deep nesting (>64), truncated strings, and bad escapes");
    }

    std::cout << "\nSummary: " << passed << " passed, " << failed << " failed.\n";
    if (failed == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    return 1;
}

int run_benchmark() {
    std::cout << "# CutZero 50-Order Fair Two-Rack Workshop Benchmark (C++20 Native)\n\n";
    auto materials = build_default_materials();
    const std::vector<std::string> mat_ids = {"birch18", "mdf18", "acrylic6", "alu2", "steel15"};

    std::mt19937_64 rng(20261220ULL);
    std::uniform_int_distribution<int> qty_dist(1, 4);
    std::uniform_int_distribution<int> part_types_dist(4, 7);

    // Seed identical starting workshop scrap piles (6 slabs) for BOTH shops
    std::vector<StockBoard> cz_rack = {
        {"REM-001", StockType::Remnant, "birch18", 1220, 820, 30, "Rack A", StockStatus::Available},
        {"REM-002", StockType::Remnant, "birch18", 1400, 620, 45, "Rack A", StockStatus::Available},
        {"REM-003", StockType::Remnant, "mdf18", 1320, 740, 22, "Rack M", StockStatus::Available},
        {"REM-004", StockType::Remnant, "acrylic6", 620, 460, 19, "Bin L", StockStatus::Available},
        {"REM-005", StockType::Remnant, "alu2", 1100, 700, 40, "Bay A", StockStatus::Available},
        {"REM-006", StockType::Remnant, "steel15", 1200, 650, 31, "Bay S", StockStatus::Available}
    };
    std::vector<StockBoard> manual_rack = cz_rack;
    int cz_next_rem_id = 7;
    int man_next_rem_id = 7;

    int total_cz_sheets = 0;
    int total_man_sheets = 0;
    int total_cz_rems_reused = 0;
    int total_man_slabs_reused = 0;
    int total_cz_harvested = 0;
    int total_man_kept = 0;
    int total_cz_exchange_overflow = 0;
    int total_man_dumpster_purged = 0;
    double total_cz_exchange_kg = 0.0;
    double total_man_purged_kg = 0.0;
    double total_cz_board_area = 0.0;
    double total_man_board_area = 0.0;
    double total_cz_waste_area = 0.0;
    double total_man_waste_area = 0.0;
    double total_cz_waste_kg = 0.0;
    double total_man_waste_kg = 0.0;
    double total_cz_co2 = 0.0;
    double total_man_co2 = 0.0;
    double total_cz_cost = 0.0;
    double total_man_cost = 0.0;
    double total_solve_ms = 0.0;
    long long total_iters = 0;

    for (int order = 1; order <= 50; ++order) {
        std::string mat_id = mat_ids[(order - 1) % mat_ids.size()];
        const MaterialProfile& mat = materials.at(mat_id);

        bool is_laser = (mat_id == "acrylic6");
        SolverConfig cfg;
        cfg.mode = is_laser ? CutMode::MaxRects : CutMode::Guillotine;
        cfg.kerf_mm = is_laser ? 0.2 : (mat_id == "birch18" || mat_id == "mdf18" ? 3.2 : 1.8);
        cfg.min_remnant_w_mm = is_laser ? 110.0 : 160.0;
        cfg.min_remnant_h_mm = is_laser ? 110.0 : 160.0;
        cfg.offcut_first = true;
        cfg.time_budget_ms = 22;
        cfg.threads = 0;

        std::uniform_real_distribution<double> w_dist(
            is_laser ? 110.0 : 190.0,
            std::min(mat.default_sheet_w_mm * 0.42, is_laser ? 480.0 : 880.0)
        );
        std::uniform_real_distribution<double> h_dist(
            is_laser ? 90.0 : 160.0,
            std::min(mat.default_sheet_h_mm * 0.48, is_laser ? 360.0 : 620.0)
        );

        std::vector<CutPart> parts;
        int n_types = part_types_dist(rng);
        for (int i = 0; i < n_types; ++i) {
            parts.push_back(CutPart{
                "O" + std::to_string(order) + "-P" + std::to_string(i + 1),
                "Part " + std::to_string(i + 1),
                mat_id,
                std::round(w_dist(rng)),
                std::round(h_dist(rng)),
                qty_dist(rng),
                mat.default_grain_locked
            });
        }

        // --- SHOP A: CutZero Circular Shop (searches all QR-indexed remnants) ---
        auto cz_rep = solve_optimization(parts, cz_rack, materials, cfg, cz_next_rem_id);
        total_cz_sheets += cz_rep.cutzero_metrics.fresh_sheets_used;
        total_cz_rems_reused += cz_rep.cutzero_metrics.remnants_consumed;
        total_cz_board_area += cz_rep.cutzero_metrics.total_board_area_m2;
        total_cz_waste_area += cz_rep.cutzero_metrics.true_waste_area_m2;
        total_cz_waste_kg += cz_rep.cutzero_metrics.true_waste_kg;
        total_cz_co2 += cz_rep.cutzero_metrics.embodied_co2e_kg;
        total_cz_cost += cz_rep.cutzero_metrics.material_cost_usd;
        total_solve_ms += cz_rep.solve_time_ms;
        total_iters += cz_rep.iterations_evaluated;

        for (auto& b : cz_rack) b.age_days += 2;
        for (const auto& l : cz_rep.cutzero_layouts) {
            if (l.board_type == StockType::Remnant) {
                cz_rack.erase(std::remove_if(cz_rack.begin(), cz_rack.end(), [&](const StockBoard& b) {
                    return b.id == l.board_id;
                }), cz_rack.end());
            }
        }
        for (const auto& l : cz_rep.cutzero_layouts) {
            for (const auto& lo : l.leftovers) {
                if (!lo.reusable) continue;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "REM-%03d", cz_next_rem_id++);
                cz_rack.push_back(StockBoard{
                    buf, StockType::Remnant, l.material_id,
                    std::floor(lo.w), std::floor(lo.h), 0, "QR Rack", StockStatus::Available
                });
                ++total_cz_harvested;
            }
        }
        while (cz_rack.size() > 40) {
            auto oldest_it = std::max_element(cz_rack.begin(), cz_rack.end(), [](const StockBoard& a, const StockBoard& b) {
                return a.age_days < b.age_days;
            });
            const auto& mat_ov = materials.at(oldest_it->material_id);
            total_cz_exchange_kg += mat_ov.area_to_kg((oldest_it->width_mm * oldest_it->height_mm) / 1e6);
            ++total_cz_exchange_overflow;
            cz_rack.erase(oldest_it);
        }

        // --- SHOP B: Typical Manual Shop (single-pass Guillotine, checks ONLY obvious >=35% slabs) ---
        double full_area_mm2 = mat.default_sheet_w_mm * mat.default_sheet_h_mm;
        std::vector<PartInstance> man_inst;
        for (const auto& p : parts) {
            for (int q = 1; q <= p.quantity; ++q) {
                man_inst.push_back(PartInstance{p.id, p.label, p.material_id, q, p.width_mm, p.height_mm, p.grain_locked});
            }
        }
        std::vector<std::size_t> man_remaining(man_inst.size());
        std::iota(man_remaining.begin(), man_remaining.end(), 0);
        std::stable_sort(man_remaining.begin(), man_remaining.end(), [&](std::size_t a, std::size_t b) {
            return man_inst[a].w * man_inst[a].h > man_inst[b].w * man_inst[b].h;
        });

        SolverConfig man_cfg = cfg;
        man_cfg.mode = CutMode::Guillotine;
        std::vector<BoardLayout> man_layouts;

        // First try obvious large wall slabs (>= 35% of full sheet area) of matching material
        for (const auto& b : manual_rack) {
            if (man_remaining.empty()) break;
            if (b.material_id != mat_id) continue;
            if (b.width_mm * b.height_mm < 0.35 * full_area_mm2) continue;
            PackResult pr = pack_guillotine_board(
                b, mat, man_inst, man_remaining, man_cfg,
                GuillotineFitRule::BestAreaFit, GuillotineSplitRule::MaximizeLargestRemainder
            );
            if (pr.layout.placements.empty()) continue;
            man_layouts.push_back(std::move(pr.layout));
            man_remaining = std::move(pr.unplaced_indices);
        }

        // Open fresh sheets for remaining parts
        int man_fresh_seq = 1;
        while (!man_remaining.empty() && man_fresh_seq <= 20) {
            StockBoard fresh;
            char buf[32];
            std::snprintf(buf, sizeof(buf), "NEW-%s-%02d", mat_id.c_str(), man_fresh_seq++);
            fresh.id = buf;
            fresh.type = StockType::FreshSheet;
            fresh.material_id = mat_id;
            fresh.width_mm = mat.default_sheet_w_mm;
            fresh.height_mm = mat.default_sheet_h_mm;
            PackResult pr = pack_guillotine_board(
                fresh, mat, man_inst, man_remaining, man_cfg,
                GuillotineFitRule::BestAreaFit, GuillotineSplitRule::MaximizeLargestRemainder
            );
            if (pr.layout.placements.empty()) break;
            man_layouts.push_back(std::move(pr.layout));
            man_remaining = std::move(pr.unplaced_indices);
        }

        ImpactMetrics man_metrics = compute_impact_metrics(man_layouts, materials, static_cast<int>(man_remaining.size()), {}, true);
        total_man_sheets += man_metrics.fresh_sheets_used;
        total_man_slabs_reused += man_metrics.remnants_consumed;
        total_man_board_area += man_metrics.total_board_area_m2;
        total_man_waste_area += man_metrics.true_waste_area_m2;
        total_man_waste_kg += man_metrics.true_waste_kg;
        total_man_co2 += man_metrics.embodied_co2e_kg;
        total_man_cost += man_metrics.material_cost_usd;

        for (auto& b : manual_rack) b.age_days += 2;
        for (const auto& l : man_layouts) {
            if (l.board_type == StockType::Remnant) {
                manual_rack.erase(std::remove_if(manual_rack.begin(), manual_rack.end(), [&](const StockBoard& b) {
                    return b.id == l.board_id;
                }), manual_rack.end());
            }
        }
        // Manual shop keeps only large obvious slabs (>=24% of full sheet); medium/small scraps go to waste
        for (const auto& l : man_layouts) {
            for (const auto& lo : l.leftovers) {
                if (!lo.baseline_kept_slab) continue;
                char buf[32];
                std::snprintf(buf, sizeof(buf), "SLAB-%03d", man_next_rem_id++);
                manual_rack.push_back(StockBoard{
                    buf, StockType::Remnant, l.material_id,
                    std::floor(lo.w), std::floor(lo.h), 0, "Wall Pile", StockStatus::Available
                });
                ++total_man_kept;
            }
        }
        // If manual wall pile exceeds 40 slots, oldest unlabeled slabs are purged to dumpster (counted as landfill waste!)
        while (manual_rack.size() > 40) {
            auto oldest_it = std::max_element(manual_rack.begin(), manual_rack.end(), [](const StockBoard& a, const StockBoard& b) {
                return a.age_days < b.age_days;
            });
            const auto& mat_ov = materials.at(oldest_it->material_id);
            double area_m2 = (oldest_it->width_mm * oldest_it->height_mm) / 1e6;
            double wt_kg = mat_ov.area_to_kg(area_m2);
            total_man_waste_area += area_m2;
            total_man_waste_kg += wt_kg;
            total_man_purged_kg += wt_kg;
            ++total_man_dumpster_purged;
            manual_rack.erase(oldest_it);
        }
    }

    double cz_waste_pct = total_cz_board_area > 0 ? (total_cz_waste_area / total_cz_board_area) * 100.0 : 0.0;
    double man_waste_pct = total_man_board_area > 0 ? (total_man_waste_area / total_man_board_area) * 100.0 : 0.0;
    double waste_red_pct = total_man_waste_kg > 0 ? ((total_man_waste_kg - total_cz_waste_kg) / total_man_waste_kg) * 100.0 : 0.0;
    double sheet_red_pct = total_man_sheets > 0 ? ((double)(total_man_sheets - total_cz_sheets) / total_man_sheets) * 100.0 : 0.0;

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "| Metric | Typical Manual Shop (40-Slot Wall Pile) | CutZero Circular Shop (40-Slot QR Rack) | Improvement |\n";
    std::cout << "| :--- | :---: | :---: | :---: |\n";
    std::cout << "| New Sheets Purchased | " << total_man_sheets << " | " << total_cz_sheets
              << " | **-" << (total_man_sheets - total_cz_sheets) << " sheets (-" << sheet_red_pct << "%)** |\n";
    std::cout << "| Landfill Waste Rate (%) | " << man_waste_pct << "% | " << cz_waste_pct
              << "% | **-" << (man_waste_pct - cz_waste_pct) << " pp** |\n";
    std::cout << "| Landfill Waste Area (m²) | " << total_man_waste_area << " | " << total_cz_waste_area
              << " | **-" << (total_man_waste_area - total_cz_waste_area) << " m²** |\n";
    std::cout << "| Landfill Waste Weight (kg) | " << total_man_waste_kg << " | " << total_cz_waste_kg
              << " | **-" << (total_man_waste_kg - total_cz_waste_kg) << " kg (-" << waste_red_pct << "%)** |\n";
    std::cout << "| Embodied CO2e (kg) | " << total_man_co2 << " | " << total_cz_co2
              << " | **-" << (total_man_co2 - total_cz_co2) << " kg CO2e** |\n";
    std::cout << "| New Sheet Spend ($) | $" << total_man_cost << " | $" << total_cz_cost
              << " | **-$" << (total_man_cost - total_cz_cost) << "** |\n\n";

    std::cout << "**Fair Two-Rack Lifecycle Telemetry (50 Sequential Orders)**\n"
              << "- Manual shop large wall slabs reused (>=35% sheet): `" << total_man_slabs_reused << "`\n"
              << "- Manual shop slabs kept on wall (>=24% sheet): `" << total_man_kept << "`\n"
              << "- Manual shop overflow slabs purged to dumpster: `" << total_man_dumpster_purged
              << "` (`" << total_man_purged_kg << " kg`)\n"
              << "- CutZero QR-indexed remnants reused: `" << total_cz_rems_reused << "`\n"
              << "- CutZero remnants harvested into 40-slot QR rack: `" << total_cz_harvested << "`\n"
              << "- CutZero overflow routed to Local Leftover Exchange: `" << total_cz_exchange_overflow
              << "` (`" << total_cz_exchange_kg << " kg`)\n"
              << "- Total layouts evaluated: `" << total_iters << "`\n"
              << "- Avg solve time per order: `" << (total_solve_ms / 50.0) << " ms`\n";
    return 0;
}

std::string resolve_web_dir(const char* argv0) {
    namespace fs = std::filesystem;
    if (fs::exists("web/index.html")) {
        return fs::absolute("web").string();
    }
    if (argv0) {
        fs::path exe_dir = fs::path(argv0).parent_path();
        if (fs::exists(exe_dir / "web/index.html")) {
            return fs::absolute(exe_dir / "web").string();
        }
    }
    return "web";
}

} // namespace

int main(int argc, char** argv) {
    bool do_test = false;
    bool do_benchmark = false;
    std::string host = "127.0.0.1";
    int port = 8080;

    if (const char* env_port = std::getenv("PORT")) {
        int p = std::atoi(env_port);
        if (p > 0 && p < 65536) port = p;
    }

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--test") {
            do_test = true;
        } else if (arg == "--benchmark") {
            do_benchmark = true;
        } else if (arg == "--serve") {
            continue;
        } else if (arg == "--port" && i + 1 < argc) {
            int p = std::atoi(argv[++i]);
            if (p > 0 && p < 65536) port = p;
        } else if (arg == "--host" && i + 1 < argc) {
            host = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "CutZero C++20 CLI\n"
                      << "  cutzero --serve [--host 127.0.0.1] [--port 8080]\n"
                      << "  cutzero --test\n"
                      << "  cutzero --benchmark\n";
            return 0;
        }
    }

    if (do_test) return run_tests();
    if (do_benchmark) return run_benchmark();

    std::string web_dir = resolve_web_dir(argc > 0 ? argv[0] : nullptr);
    return run_http_server(host, port, web_dir);
}
