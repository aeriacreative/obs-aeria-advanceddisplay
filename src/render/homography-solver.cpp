#include "homography-solver.hpp"
#include <cmath>
#include <algorithm>

namespace AeriaDisplay {

Matrix3x3 Matrix3x3::Identity() {
    Matrix3x3 res;
    res.m[0][0] = 1.0f; res.m[0][1] = 0.0f; res.m[0][2] = 0.0f;
    res.m[1][0] = 0.0f; res.m[1][1] = 1.0f; res.m[1][2] = 0.0f;
    res.m[2][0] = 0.0f; res.m[2][1] = 0.0f; res.m[2][2] = 1.0f;
    return res;
}

bool Matrix3x3::Invert(Matrix3x3& out) const {
    float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
                m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
                m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);

    if (std::fabs(det) < 1e-9f) {
        out = Identity();
        return false;
    }

    float invDet = 1.0f / det;

    out.m[0][0] =  (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * invDet;
    out.m[0][1] = -(m[0][1] * m[2][2] - m[0][2] * m[2][1]) * invDet;
    out.m[0][2] =  (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * invDet;

    out.m[1][0] = -(m[1][0] * m[2][2] - m[1][2] * m[2][0]) * invDet;
    out.m[1][1] =  (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * invDet;
    out.m[1][2] = -(m[0][0] * m[1][2] - m[0][2] * m[1][0]) * invDet;

    out.m[2][0] =  (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * invDet;
    out.m[2][1] = -(m[0][0] * m[2][1] - m[0][1] * m[2][0]) * invDet;
    out.m[2][2] =  (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * invDet;

    return true;
}

Point2D Matrix3x3::Transform(const Point2D& pt) const {
    float x = m[0][0] * pt.x + m[0][1] * pt.y + m[0][2];
    float y = m[1][0] * pt.x + m[1][1] * pt.y + m[1][2];
    float w = m[2][0] * pt.x + m[2][1] * pt.y + m[2][2];

    if (std::fabs(w) > 1e-7f) {
        return Point2D(x / w, y / w);
    }
    return Point2D(x, y);
}

// Solves 8 linear equations with 8 unknowns A * x = b via Gaussian elimination with partial pivoting
static bool Solve8x8(float A[8][8], float b[8], float x[8]) {
    for (int col = 0; col < 8; ++col) {
        // Find pivot
        int pivotRow = col;
        float maxVal = std::fabs(A[col][col]);
        for (int r = col + 1; r < 8; ++r) {
            float val = std::fabs(A[r][col]);
            if (val > maxVal) {
                maxVal = val;
                pivotRow = r;
            }
        }

        if (maxVal < 1e-9f) return false;

        // Swap pivot row
        if (pivotRow != col) {
            for (int k = col; k < 8; ++k) {
                std::swap(A[col][k], A[pivotRow][k]);
            }
            std::swap(b[col], b[pivotRow]);
        }

        // Eliminate below
        for (int r = col + 1; r < 8; ++r) {
            float factor = A[r][col] / A[col][col];
            for (int k = col; k < 8; ++k) {
                A[r][k] -= factor * A[col][k];
            }
            b[r] -= factor * b[col];
        }
    }

    // Back substitution
    for (int r = 7; r >= 0; --r) {
        float sum = b[r];
        for (int k = r + 1; k < 8; ++k) {
            sum -= A[r][k] * x[k];
        }
        x[r] = sum / A[r][r];
    }

    return true;
}

bool HomographySolver::FindHomography(const Point2D src[4], const Point2D dst[4], Matrix3x3& outH) {
    float A[8][8] = {0};
    float b[8] = {0};

    for (int i = 0; i < 4; ++i) {
        float sx = src[i].x;
        float sy = src[i].y;
        float dx = dst[i].x;
        float dy = dst[i].y;

        int r0 = i * 2;
        int r1 = i * 2 + 1;

        // Equation 1: dx = (h00*sx + h01*sy + h02) / (h20*sx + h21*sy + 1)
        A[r0][0] = sx;
        A[r0][1] = sy;
        A[r0][2] = 1.0f;
        A[r0][3] = 0.0f;
        A[r0][4] = 0.0f;
        A[r0][5] = 0.0f;
        A[r0][6] = -dx * sx;
        A[r0][7] = -dx * sy;
        b[r0]    = dx;

        // Equation 2: dy = (h10*sx + h11*sy + h12) / (h20*sx + h21*sy + 1)
        A[r1][0] = 0.0f;
        A[r1][1] = 0.0f;
        A[r1][2] = 0.0f;
        A[r1][3] = sx;
        A[r1][4] = sy;
        A[r1][5] = 1.0f;
        A[r1][6] = -dy * sx;
        A[r1][7] = -dy * sy;
        b[r1]    = dy;
    }

    float h[8] = {0};
    if (!Solve8x8(A, b, h)) {
        outH = Matrix3x3::Identity();
        return false;
    }

    outH.m[0][0] = h[0]; outH.m[0][1] = h[1]; outH.m[0][2] = h[2];
    outH.m[1][0] = h[3]; outH.m[1][1] = h[4]; outH.m[1][2] = h[5];
    outH.m[2][0] = h[6]; outH.m[2][1] = h[7]; outH.m[2][2] = 1.0f;

    return true;
}

bool HomographySolver::FindInverseHomography(const Point2D dst[4], float srcW, float srcH, Matrix3x3& outInvH) {
    if (srcW <= 0.0f || srcH <= 0.0f) {
        outInvH = Matrix3x3::Identity();
        return false;
    }

    // Source coordinates are normalized UV [0, 1]
    Point2D srcUV[4] = {
        Point2D(0.0f, 0.0f),
        Point2D(1.0f, 0.0f),
        Point2D(1.0f, 1.0f),
        Point2D(0.0f, 1.0f)
    };

    Matrix3x3 forwardH;
    if (FindHomography(srcUV, dst, forwardH)) {
        return forwardH.Invert(outInvH);
    }

    outInvH = Matrix3x3::Identity();
    return false;
}

} // namespace AeriaDisplay
