#pragma once

#include "types.hpp"

#include <array>

namespace cutzero {

// Measures a planar workshop offcut from 4 image-space corners using a known
// rectangular reference object (e.g., A4 sheet 210x297mm or ID card 85.6x53.98mm).
// Corner order expected: top-left, top-right, bottom-right, bottom-left.
VisionMeasurementResult measure_offcut_homography(
    const std::array<Point2D, 4>& ref_px,
    double ref_w_mm,
    double ref_h_mm,
    const std::array<Point2D, 4>& target_px
);

} // namespace cutzero
