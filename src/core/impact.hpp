#pragma once

#include "types.hpp"

#include <map>
#include <vector>

namespace cutzero {

ImpactMetrics compute_impact_metrics(
    const std::vector<BoardLayout>& layouts,
    const std::map<std::string, MaterialProfile>& materials,
    int unplaced_count,
    const std::vector<std::string>& unplaced_labels,
    bool is_baseline_shop
);

ComparisonDelta compute_comparison_delta(
    const ImpactMetrics& cutzero,
    const ImpactMetrics& baseline
);

// Assigns preview remnant IDs (e.g., REM-NEW-01) to reusable leftovers for UI/labeling.
void assign_preview_remnant_ids(std::vector<BoardLayout>& layouts, int next_sequence_start = 1);

} // namespace cutzero
