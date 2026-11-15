#pragma once

#include "core/display-types.hpp"
#include <array>

namespace AeriaDisplay {

// 3x3 Matrix for 2D Projective Homography
struct Matrix3x3 {
    // Row-major order: [row][col]
    float m[3][3] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}
    };

    static Matrix3x3 Identity();
    bool Invert(Matrix3x3& out) const;
    Point2D Transform(const Point2D& pt) const;
};

class HomographySolver {
public:
    // Computes the 3x3 homography matrix H such that H * src[i] = dst[i] for i in 0..3
    static bool FindHomography(const Point2D src[4], const Point2D dst[4], Matrix3x3& outH);

    // Computes the inverse homography matrix mapping destination coordinates back to source UV [0, 1]
    static bool FindInverseHomography(const Point2D dst[4], float srcW, float srcH, Matrix3x3& outInvH);
};

} // namespace AeriaDisplay
