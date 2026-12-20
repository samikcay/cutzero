#pragma once

#include "guillotine.hpp"

#include <cstddef>
#include <vector>

namespace cutzero {

enum class MaxRectsFitRule {
    BestShortSideFit,
    BestAreaFit,
    BottomLeft,
    ContactPoint
};

// Packs as many parts from `parts[order]` as fit onto `board` using Jylanki
// MaxRects free-nesting for CNC routers and laser cutters with kerf spacing.
PackResult pack_maxrects_board(
    const StockBoard& board,
    const MaterialProfile& material,
    const std::vector<PartInstance>& parts,
    const std::vector<std::size_t>& order,
    const SolverConfig& config,
    MaxRectsFitRule fit_rule
);

} // namespace cutzero
