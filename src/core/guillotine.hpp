#pragma once

#include "types.hpp"

#include <cstddef>
#include <vector>

namespace cutzero {

enum class GuillotineFitRule {
    BestAreaFit,
    BestShortSideFit,
    BestLongSideFit,
    BottomLeft
};

enum class GuillotineSplitRule {
    MaximizeLargestRemainder,
    ShorterLeftoverAxis,
    LongerLeftoverAxis
};

struct PackResult {
    BoardLayout layout;
    std::vector<std::size_t> unplaced_indices;
};

// Packs as many parts from `parts[order]` as fit onto `board` using exact
// edge-to-edge 2D guillotine cuts with kerf deduction and optional grain lock.
PackResult pack_guillotine_board(
    const StockBoard& board,
    const MaterialProfile& material,
    const std::vector<PartInstance>& parts,
    const std::vector<std::size_t>& order,
    const SolverConfig& config,
    GuillotineFitRule fit_rule,
    GuillotineSplitRule split_rule
);

} // namespace cutzero
