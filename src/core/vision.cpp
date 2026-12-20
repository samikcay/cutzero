#include "vision.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace cutzero {

namespace {

bool solve_linear_8x8(std::array<std::array<double, 9>, 8>& a, std::array<double, 8>& x) {
    for (int col = 0; col < 8; ++col) {
        int pivot_row = col;
        double max_abs = std::fabs(a[col][col]);
        for (int r = col + 1; r < 8; ++r) {
            double v = std::fabs(a[r][col]);
            if (v > max_abs) {
                max_abs = v;
                pivot_row = r;
            }
        }
        if (max_abs < 1e-11 || !std::isfinite(max_abs)) {
            return false;
        }
        if (pivot_row != col) {
            std::swap(a[col], a[pivot_row]);
        }
        double pivot = a[col][col];
        for (int c = col; c < 9; ++c) {
            a[col][c] /= pivot;
        }
        for (int r = 0; r < 8; ++r) {
            if (r == col) continue;
            double factor = a[r][col];
            if (std::fabs(factor) < 1e-15) continue;
            for (int c = col; c < 9; ++c) {
                a[r][c] -= factor * a[col][c];
            }
        }
    }
    for (int i = 0; i < 8; ++i) {
        if (!std::isfinite(a[i][8])) return false;
        x[i] = a[i][8];
    }
    return true;
}

bool solve_linear_3x3(std::array<std::array<double, 4>, 3>& a, std::array<double, 3>& x) {
    for (int col = 0; col < 3; ++col) {
        int pivot_row = col;
        double max_abs = std::fabs(a[col][col]);
        for (int r = col + 1; r < 3; ++r) {
            double v = std::fabs(a[r][col]);
            if (v > max_abs) {
                max_abs = v;
                pivot_row = r;
            }
        }
        if (max_abs < 1e-11 || !std::isfinite(max_abs)) {
            return false;
        }
        if (pivot_row != col) {
            std::swap(a[col], a[pivot_row]);
        }
        double pivot = a[col][col];
        for (int c = col; c < 4; ++c) {
            a[col][c] /= pivot;
        }
        for (int r = 0; r < 3; ++r) {
            if (r == col) continue;
            double factor = a[r][col];
            if (std::fabs(factor) < 1e-15) continue;
            for (int c = col; c < 4; ++c) {
                a[r][c] -= factor * a[col][c];
            }
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(a[i][3])) return false;
        x[i] = a[i][3];
    }
    return true;
}

bool solve_affine_fallback(
    const std::array<Point2D, 4>& ref_ordered,
    const std::array<Point2D, 4>& ref_mm,
    const std::array<Point2D, 4>& target_ordered,
    std::array<Point2D, 4>& out_mm
) {
    // Center image coordinates to keep the 3x3 normal equations well-conditioned
    double u_mean = 0.0, v_mean = 0.0;
    for (int i = 0; i < 4; ++i) {
        u_mean += ref_ordered[i].x;
        v_mean += ref_ordered[i].y;
    }
    u_mean *= 0.25;
    v_mean *= 0.25;

    std::array<std::array<double, 3>, 3> utu{};
    std::array<double, 3> utx{};
    std::array<double, 3> uty{};
    for (int i = 0; i < 4; ++i) {
        double row[3] = {ref_ordered[i].x - u_mean, ref_ordered[i].y - v_mean, 1.0};
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                utu[r][c] += row[r] * row[c];
            }
            utx[r] += row[r] * ref_mm[i].x;
            uty[r] += row[r] * ref_mm[i].y;
        }
    }

    std::array<std::array<double, 4>, 3> ax{};
    std::array<std::array<double, 4>, 3> ay{};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            ax[r][c] = utu[r][c];
            ay[r][c] = utu[r][c];
        }
        ax[r][3] = utx[r];
        ay[r][3] = uty[r];
    }

    std::array<double, 3> cx{}, cy{};
    if (!solve_linear_3x3(ax, cx) || !solve_linear_3x3(ay, cy)) {
        return false;
    }

    for (int i = 0; i < 4; ++i) {
        double u = target_ordered[i].x - u_mean;
        double v = target_ordered[i].y - v_mean;
        out_mm[i].x = cx[0] * u + cx[1] * v + cx[2];
        out_mm[i].y = cy[0] * u + cy[1] * v + cy[2];
        if (!std::isfinite(out_mm[i].x) || !std::isfinite(out_mm[i].y)) {
            return false;
        }
    }
    return true;
}

double dist(const Point2D& a, const Point2D& b) {
    double dx = a.x - b.x;
    double dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

double corner_angle_deg(const Point2D& prev, const Point2D& curr, const Point2D& next) {
    double v1x = prev.x - curr.x;
    double v1y = prev.y - curr.y;
    double v2x = next.x - curr.x;
    double v2y = next.y - curr.y;
    double n1 = std::sqrt(v1x * v1x + v1y * v1y);
    double n2 = std::sqrt(v2x * v2x + v2y * v2y);
    if (n1 < 1e-9 || n2 < 1e-9) return 0.0;
    double cos_a = (v1x * v2x + v1y * v2y) / (n1 * n2);
    cos_a = std::clamp(cos_a, -1.0, 1.0);
    return std::acos(cos_a) * (180.0 / 3.14159265358979323846);
}

double polygon_area(const std::array<Point2D, 4>& p) {
    double sum = 0.0;
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        sum += p[i].x * p[j].y - p[j].x * p[i].y;
    }
    return std::fabs(sum) * 0.5;
}

double cross2(const Point2D& o, const Point2D& a, const Point2D& b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

bool is_strictly_convex_cw(const std::array<Point2D, 4>& p) {
    for (int i = 0; i < 4; ++i) {
        double c = cross2(p[i], p[(i + 1) % 4], p[(i + 2) % 4]);
        if (c <= 1.0) return false;
    }
    return true;
}

bool canonicalize_quad_clockwise(std::array<Point2D, 4>& pts, bool preserve_start_if_valid) {
    if (preserve_start_if_valid && is_strictly_convex_cw(pts)) {
        return true;
    }
    double cx = 0.0, cy = 0.0;
    for (const auto& p : pts) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
        cx += p.x;
        cy += p.y;
    }
    cx *= 0.25;
    cy *= 0.25;

    // In screen coords (+x right, +y down), increasing atan2 sorts clockwise visually
    std::sort(pts.begin(), pts.end(), [&](const Point2D& a, const Point2D& b) {
        return std::atan2(a.y - cy, a.x - cx) < std::atan2(b.y - cy, b.x - cx);
    });

    // Rotate so pts[0] is top-left (minimum x + y)
    int tl_idx = 0;
    double best_sum = pts[0].x + pts[0].y;
    for (int i = 1; i < 4; ++i) {
        double s = pts[i].x + pts[i].y;
        if (s < best_sum) {
            best_sum = s;
            tl_idx = i;
        }
    }
    std::rotate(pts.begin(), pts.begin() + tl_idx, pts.end());

    return is_strictly_convex_cw(pts);
}

} // namespace

VisionMeasurementResult measure_offcut_homography(
    const std::array<Point2D, 4>& ref_px,
    double ref_w_mm,
    double ref_h_mm,
    const std::array<Point2D, 4>& target_px
) {
    VisionMeasurementResult res;
    if (ref_w_mm <= 1.0 || ref_h_mm <= 1.0 || !std::isfinite(ref_w_mm) || !std::isfinite(ref_h_mm)) {
        res.error = "Reference object dimensions must be positive numbers in millimeters.";
        return res;
    }
    std::array<Point2D, 4> ref_ordered = ref_px;
    std::array<Point2D, 4> target_ordered = target_px;
    if (!canonicalize_quad_clockwise(ref_ordered, true)) {
        res.error = "Reference corners are collinear or form a concave/overlapping shape.";
        return res;
    }
    if (!canonicalize_quad_clockwise(target_ordered, false)) {
        res.error = "Offcut corners are collinear or form a concave/overlapping shape.";
        return res;
    }

    // Check area AFTER untangling so symmetric crossed bowties (signed area 0) are accepted
    if (polygon_area(ref_ordered) < 10.0) {
        res.error = "Reference corners are degenerate or too close together.";
        return res;
    }
    if (polygon_area(target_ordered) < 10.0) {
        res.error = "Offcut corners are degenerate or too close together.";
        return res;
    }

    // World coordinates for reference rectangle (clockwise TL, TR, BR, BL)
    std::array<Point2D, 4> ref_mm = {
        Point2D{0.0, 0.0},
        Point2D{ref_w_mm, 0.0},
        Point2D{ref_w_mm, ref_h_mm},
        Point2D{0.0, ref_h_mm}
    };

    // Build 8x8 DLT system mapping image (u, v) -> world (X, Y) with h22 = 1
    std::array<std::array<double, 9>, 8> mat{};
    for (int i = 0; i < 4; ++i) {
        double u = ref_ordered[i].x;
        double v = ref_ordered[i].y;
        double X = ref_mm[i].x;
        double Y = ref_mm[i].y;

        int r0 = i * 2;
        mat[r0] = {u, v, 1.0, 0.0, 0.0, 0.0, -u * X, -v * X, X};
        int r1 = i * 2 + 1;
        mat[r1] = {0.0, 0.0, 0.0, u, v, 1.0, -u * Y, -v * Y, Y};
    }

    std::array<Point2D, 4> out_mm{};
    bool used_affine_fallback = false;
    bool projective_ok = false;

    std::array<double, 8> h{};
    if (solve_linear_8x8(mat, h)) {
        projective_ok = true;
        for (int i = 0; i < 4; ++i) {
            double u = target_ordered[i].x;
            double v = target_ordered[i].y;
            double denom = h[6] * u + h[7] * v + 1.0;
            if (denom <= 0.08 || !std::isfinite(denom)) {
                projective_ok = false;
                break;
            }
            out_mm[i].x = (h[0] * u + h[1] * v + h[2]) / denom;
            out_mm[i].y = (h[3] * u + h[4] * v + h[5]) / denom;
            if (!std::isfinite(out_mm[i].x) || !std::isfinite(out_mm[i].y)) {
                projective_ok = false;
                break;
            }
        }
        if (projective_ok) {
            double max_edge = std::max({
                dist(out_mm[0], out_mm[1]),
                dist(out_mm[1], out_mm[2]),
                dist(out_mm[2], out_mm[3]),
                dist(out_mm[3], out_mm[0])
            });
            if (!std::isfinite(max_edge) || max_edge > 12000.0) {
                projective_ok = false;
            }
        }
    }

    if (!projective_ok) {
        // Fallback to least-squares 2D affine projection when reference perspective
        // pushes the projective horizon across or near the target offcut.
        if (!solve_affine_fallback(ref_ordered, ref_mm, target_ordered, out_mm)) {
            res.error = "Could not solve perspective or affine transform (collinear reference corners).";
            return res;
        }
        used_affine_fallback = true;
    }

    res.top_edge_mm = dist(out_mm[0], out_mm[1]);
    res.right_edge_mm = dist(out_mm[1], out_mm[2]);
    res.bottom_edge_mm = dist(out_mm[2], out_mm[3]);
    res.left_edge_mm = dist(out_mm[3], out_mm[0]);

    res.width_mm = (res.top_edge_mm + res.bottom_edge_mm) * 0.5;
    res.height_mm = (res.left_edge_mm + res.right_edge_mm) * 0.5;

    // Conservative inscribed rectangle dimensions usable for guaranteed nesting
    res.usable_w_mm = std::floor(std::min(res.top_edge_mm, res.bottom_edge_mm));
    res.usable_h_mm = std::floor(std::min(res.left_edge_mm, res.right_edge_mm));

    if (res.usable_w_mm < 10.0 || res.usable_h_mm < 10.0 ||
        res.width_mm > 12000.0 || res.height_mm > 12000.0) {
        res.error = "Measured dimensions are outside plausible sheet bounds (10mm - 12000mm). Check corner placement.";
        return res;
    }

    // Rectangularity confidence metric from deviation of corners from 90 degrees
    double total_err = 0.0;
    for (int i = 0; i < 4; ++i) {
        double ang = corner_angle_deg(out_mm[(i + 3) % 4], out_mm[i], out_mm[(i + 1) % 4]);
        total_err += std::fabs(90.0 - ang);
    }
    res.avg_angle_error_deg = total_err * 0.25;

    double w_diff = std::fabs(res.top_edge_mm - res.bottom_edge_mm) / std::max(res.width_mm, 1.0);
    double h_diff = std::fabs(res.left_edge_mm - res.right_edge_mm) / std::max(res.height_mm, 1.0);
    double conf = 100.0 - res.avg_angle_error_deg * 3.0 - (w_diff + h_diff) * 45.0;
    if (used_affine_fallback) {
        conf = std::min(conf, 78.0);
    }
    res.confidence_pct = std::clamp(conf, 25.0, 99.9);

    res.area_m2 = (res.usable_w_mm * res.usable_h_mm) / 1e6;

    // Normalize rectified corners relative to minimum X/Y for preview display
    double min_x = out_mm[0].x;
    double min_y = out_mm[0].y;
    for (int i = 1; i < 4; ++i) {
        min_x = std::min(min_x, out_mm[i].x);
        min_y = std::min(min_y, out_mm[i].y);
    }
    res.rectified_corners_mm.clear();
    for (int i = 0; i < 4; ++i) {
        res.rectified_corners_mm.push_back(Point2D{out_mm[i].x - min_x, out_mm[i].y - min_y});
    }

    res.ok = true;
    return res;
}

} // namespace cutzero
