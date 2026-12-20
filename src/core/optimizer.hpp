#pragma once

#include "types.hpp"

#include <map>
#include <vector>

namespace cutzero {

// Solves the full multi-material cutting job with CutZero (Offcut-First +
// multi-threaded Simulated Annealing) and computes the head-to-head comparison
// against a Fresh-Sheet-Only Baseline shop workflow.
OptimizationReport solve_optimization(
    const std::vector<CutPart>& parts,
    const std::vector<StockBoard>& inventory,
    const std::map<std::string, MaterialProfile>& materials,
    const SolverConfig& config,
    int preview_remnant_seq_start = 1
);

} // namespace cutzero
