#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>

namespace AeriaDisplay {

struct Point2D {
    float x = 0.0f;
    float y = 0.0f;

    Point2D() = default;
    Point2D(float in_x, float in_y) : x(in_x), y(in_y) {}

    bool operator==(const Point2D& other) const {
        return std::fabs(x - other.x) < 0.001f && std::fabs(y - other.y) < 0.001f;
    }
    bool operator!=(const Point2D& other) const {
        return !(*this == other);
    }
};

enum class SourceType {
    Frame = 0,     // Slice / Output Mapping Frame (Upper Zone)
    ProgramOut = 1,// OBS Main Program Output (Lower Zone)
    Scene = 2,     // OBS Scene by Name (Lower Zone)
    Canvas = 3,    // Another Virtual Canvas by ID/Name (Lower Zone)
    ObsSource = 4,  // Specific OBS Source by Name (Lower Zone)
    TestCard = 5,    // Procedural Test Card (Lower Zone)
    OutputMask = 6   // Output-only masking shape (Upper Zone with Frames, Canvas Output only)
};

inline bool IsFrameType(SourceType type) {
    return type == SourceType::Frame;
}
inline bool IsTestCardType(SourceType type) {
    return type == SourceType::TestCard;
}
inline bool IsOutputMaskType(SourceType type) {
    return type == SourceType::OutputMask;
}
// Tipe yang memakai OutputTransform (posisi/quad di ruang Canvas Output).
inline bool IsOutputTransformType(SourceType type) {
    return IsFrameType(type) || IsOutputMaskType(type);
}

// CanvasFeed: sumber gambar dari Virtual Canvas lain (SourceType::Canvas).
enum class CanvasFeed {
    Input = 0,   // Composite zona input saja (default)
    Output = 1   // Hasil output (frame sudah di-warp)
};

inline bool IsInputOnlyType(SourceType type) {
    return !IsFrameType(type) && !IsTestCardType(type);
}

enum class CanvasViewTab {
    Input = 0,
    Output = 1
};

enum class OutputEditMode {
    EditPoint = 0,
    Transform = 1
};

struct InputTransform {
    float x = 0.0f;
    float y = 0.0f;
    float width = 1920.0f;
    float height = 1080.0f;
    float crop_left = 0.0f;
    float crop_top = 0.0f;
    float crop_right = 0.0f;
    float crop_bottom = 0.0f;
    float rotation = 0.0f; // in degrees
    bool flip_h = false;
    bool flip_v = false;
    float opacity = 1.0f;

    // --- Frame masking (SourceType::Frame) ---
    // Masking menyatu dengan Frame: memotong area composite input milik Frame.
    // Nilai dalam piksel ruang canvas input; feather = lebar tepi lunak (px).
    float mask_left = 0.0f;
    float mask_top = 0.0f;
    float mask_right = 0.0f;
    float mask_bottom = 0.0f;
    bool mask_invert = false;
    float mask_feather = 0.0f;

    bool HasFrameMask() const {
        return mask_left > 0.05f || mask_top > 0.05f || mask_right > 0.05f ||
               mask_bottom > 0.05f || mask_invert || mask_feather > 0.05f;
    }
};


struct TestCardSettings {
    // Test pattern generator yang dirender per-Frame (tidak punya ukuran sendiri).
    // Warna tiap Frame diturunkan deterministik dari (seed, id Frame); ganti seed =
    // semua Frame mendapat warna acak baru.
    uint32_t seed = 0x5EED5EED;
    int brightness = 50;      // kecerahan warna sekunder, persen (10..90)
    int cabinet_size = 64;    // ukuran satu kotak checker dalam px canvas (makin kecil = makin banyak kotak)
    bool draw_checker = true;
    bool draw_crosshair = true;
    bool draw_circle = true;
    bool show_label = true;
    float label_scale = 1.0f; // 0.5 .. 2.0
    // Motion test: thin white gradient band sweeping diagonally (top-left -> bottom-right)
    bool gradient_sweep = false;
    bool gradient_per_frame = false; // false = whole canvas, true = per Frame
};

struct OutputTransform {
    OutputEditMode edit_mode = OutputEditMode::Transform;
    float pos_x = 0.0f;
    float pos_y = 0.0f;
    float width = 1920.0f;
    float height = 1080.0f;
    float scale_x = 1.0f;
    float scale_y = 1.0f;
    float rotation = 0.0f; // in degrees
    bool flip_h = false; // Flip konten horizontal (kiri-kanan)
    bool flip_v = false; // Flip konten vertikal (atas-bawah)

    // 4 Corner points: 0=TL, 1=TR, 2=BR, 3=BL (in Output Canvas coordinate space)
    Point2D corners[4] = {
        Point2D(0.0f, 0.0f),
        Point2D(1920.0f, 0.0f),
        Point2D(1920.0f, 1080.0f),
        Point2D(0.0f, 1080.0f)
    };

    // Subdivision grid: square presets (1–4) or custom X/Y
    // subdivisionX = columns, subdivisionY = rows
    int subdivisionX = 1;
    int subdivisionY = 1;

    // Legacy field kept for serialization compat — not used for rendering
    int subdivision = 1;

    // Grid points: (subdivisionX + 1) * (subdivisionY + 1) control points
    std::vector<Point2D> grid_points;

    void ResetCorners(float w, float h, float offsetX = 0.0f, float offsetY = 0.0f) {
        width = w;
        height = h;
        pos_x = offsetX;
        pos_y = offsetY;
        scale_x = 1.0f;
        scale_y = 1.0f;
        rotation = 0.0f;

        corners[0] = Point2D(offsetX, offsetY);
        corners[1] = Point2D(offsetX + w, offsetY);
        corners[2] = Point2D(offsetX + w, offsetY + h);
        corners[3] = Point2D(offsetX, offsetY + h);

        RebuildGridPoints();
        UpdateDerivedTransform();
    }

    void UpdateDerivedTransform() {
        float minX = corners[0].x;
        float maxX = minX;
        float minY = corners[0].y;
        float maxY = minY;
        for (int i = 1; i < 4; ++i) {
            minX = std::min(minX, corners[i].x);
            maxX = std::max(maxX, corners[i].x);
            minY = std::min(minY, corners[i].y);
            maxY = std::max(maxY, corners[i].y);
        }
        pos_x = minX;
        pos_y = minY;
        width = maxX - minX;
        height = maxY - minY;
    }

    // Maps a normalized local coordinate (u,v) in [0,1]^2 through the
    // projective transform defined by corners[0..3] (TL, TR, BR, BL).
    // Using the true homography (instead of bilinear interpolation) keeps the
    // subdivided mesh identical to the 1x1 inverse-homography render path, so
    // enabling subdivision no longer shifts or stretches the preview.
    Point2D HomographyPoint(float u, float v) const {
        const Point2D& q0 = corners[0];
        const Point2D& q1 = corners[1];
        const Point2D& q2 = corners[2];
        const Point2D& q3 = corners[3];

        double dx1 = static_cast<double>(q1.x - q2.x);
        double dx2 = static_cast<double>(q3.x - q2.x);
        double dx3 = static_cast<double>(q0.x - q1.x + q2.x - q3.x);
        double dy1 = static_cast<double>(q1.y - q2.y);
        double dy2 = static_cast<double>(q3.y - q2.y);
        double dy3 = static_cast<double>(q0.y - q1.y + q2.y - q3.y);

        double g = 0.0, h = 0.0;
        bool perspective = (std::fabs(dx3) > 1e-6 || std::fabs(dy3) > 1e-6);
        if (perspective) {
            double den = dx1 * dy2 - dx2 * dy1;
            if (std::fabs(den) > 1e-9) {
                g = (dx3 * dy2 - dx2 * dy3) / den;
                h = (dx1 * dy3 - dx3 * dy1) / den;
            } else {
                perspective = false;
            }
        }

        double du = u;
        double dv = v;
        if (perspective) {
            double a = static_cast<double>(q1.x - q0.x) + g * q1.x;
            double b = static_cast<double>(q3.x - q0.x) + h * q3.x;
            double c = q0.x;
            double d = static_cast<double>(q1.y - q0.y) + g * q1.y;
            double e = static_cast<double>(q3.y - q0.y) + h * q3.y;
            double f = q0.y;
            double w = g * du + h * dv + 1.0;
            if (std::fabs(w) > 1e-9) {
                return Point2D(static_cast<float>((a * du + b * dv + c) / w),
                               static_cast<float>((d * du + e * dv + f) / w));
            }
        }

        // Fallback (affine/parallelogram): exact bilinear interpolation.
        Point2D leftEdge(q0.x * (1.0f - v) + q3.x * v,
                         q0.y * (1.0f - v) + q3.y * v);
        Point2D rightEdge(q1.x * (1.0f - v) + q2.x * v,
                          q1.y * (1.0f - v) + q2.y * v);
        return Point2D(leftEdge.x * (1.0f - u) + rightEdge.x * u,
                       leftEdge.y * (1.0f - u) + rightEdge.y * u);
    }

    void RebuildGridPoints() {
        int cols = subdivisionX;
        int rows = subdivisionY;
        if (cols < 1) cols = 1;
        if (rows < 1) rows = 1;

        int colPts = cols + 1;
        int rowPts = rows + 1;
        grid_points.clear();
        grid_points.reserve(colPts * rowPts);

        // Projective interpolation across the 4 corners: grid control points
        // sit on the same homography used by the 1x1 render path.
        for (int row = 0; row < rowPts; ++row) {
            float v = static_cast<float>(row) / static_cast<float>(rows);
            for (int col = 0; col < colPts; ++col) {
                float u = static_cast<float>(col) / static_cast<float>(cols);
                grid_points.push_back(HomographyPoint(u, v));
            }
        }
    }

    // Detects grids that still use the old bilinear default positions (no manual
    // mesh edits) so they can be migrated to the projective layout on load.
    bool GridMatchesBilinearDefault() const {
        int cols = std::max(1, subdivisionX);
        int rows = std::max(1, subdivisionY);
        int colPts = cols + 1;
        int rowPts = rows + 1;
        if (static_cast<int>(grid_points.size()) != colPts * rowPts) return false;

        for (int row = 0; row < rowPts; ++row) {
            float v = static_cast<float>(row) / static_cast<float>(rows);
            Point2D leftEdge(corners[0].x * (1.0f - v) + corners[3].x * v,
                             corners[0].y * (1.0f - v) + corners[3].y * v);
            Point2D rightEdge(corners[1].x * (1.0f - v) + corners[2].x * v,
                              corners[1].y * (1.0f - v) + corners[2].y * v);
            for (int col = 0; col < colPts; ++col) {
                float u = static_cast<float>(col) / static_cast<float>(cols);
                Point2D p(leftEdge.x * (1.0f - u) + rightEdge.x * u,
                          leftEdge.y * (1.0f - u) + rightEdge.y * u);
                const Point2D& g = grid_points[row * colPts + col];
                if (std::fabs(g.x - p.x) > 0.5f || std::fabs(g.y - p.y) > 0.5f) {
                    return false;
                }
            }
        }
        return true;
    }

    void MigrateGridToHomography() {
        if (GridMatchesBilinearDefault()) RebuildGridPoints();
    }

    // Interpolate existing grid into a new subdivision size (arrow-key increment).
    // Before interpolating, re-syncs grid_points from corners[] when the old grid
    // is a 1x1 baseline (4 pts) so that perspective corner-drag is preserved.
    // Returns false if grid size is unexpected; caller should RebuildGridPoints() then.
    bool TryInterpolateGridTo(int newSx, int newSy) {
        if (newSx < 1) newSx = 1;
        if (newSy < 1) newSy = 1;
        int oldSx = subdivisionX < 1 ? 1 : subdivisionX;
        int oldSy = subdivisionY < 1 ? 1 : subdivisionY;

        // From a baseline (or an unedited bilinear grid) there are no manual
        // control-point edits to preserve. Rebuild directly from the projective
        // transform so the subdivided mesh exactly matches the pre-subdivision
        // geometry (no shifting / oval distortion).
        if ((oldSx == 1 && oldSy == 1) || GridMatchesBilinearDefault()) {
            subdivisionX = newSx;
            subdivisionY = newSy;
            subdivision  = newSx;
            RebuildGridPoints();
            return true;
        }

        int oldColPts = oldSx + 1;
        int oldRowPts = oldSy + 1;

        if (static_cast<int>(grid_points.size()) != oldColPts * oldRowPts)
            return false;

        int newColPts = newSx + 1;
        int newRowPts = newSy + 1;
        std::vector<Point2D> newGrid;
        newGrid.reserve(newColPts * newRowPts);

        for (int row = 0; row < newRowPts; ++row) {
            float v       = (newSy > 0) ? static_cast<float>(row) / newSy : 0.0f;
            float oldRowF = v * static_cast<float>(oldSy);
            int   r0      = std::max(0, std::min(oldSy, static_cast<int>(std::floor(oldRowF))));
            int   r1      = std::min(r0 + 1, oldSy);
            float rv      = oldRowF - static_cast<float>(r0);

            for (int col = 0; col < newColPts; ++col) {
                float u       = (newSx > 0) ? static_cast<float>(col) / newSx : 0.0f;
                float oldColF = u * static_cast<float>(oldSx);
                int   c0      = std::max(0, std::min(oldSx, static_cast<int>(std::floor(oldColF))));
                int   c1      = std::min(c0 + 1, oldSx);
                float cu      = oldColF - static_cast<float>(c0);

                const Point2D& p00 = grid_points[r0 * oldColPts + c0];
                const Point2D& p10 = grid_points[r0 * oldColPts + c1];
                const Point2D& p01 = grid_points[r1 * oldColPts + c0];
                const Point2D& p11 = grid_points[r1 * oldColPts + c1];

                Point2D p;
                p.x = p00.x*(1-cu)*(1-rv) + p10.x*cu*(1-rv)
                    + p01.x*(1-cu)*rv      + p11.x*cu*rv;
                p.y = p00.y*(1-cu)*(1-rv) + p10.y*cu*(1-rv)
                    + p01.y*(1-cu)*rv      + p11.y*cu*rv;
                newGrid.push_back(p);
            }
        }

        grid_points  = std::move(newGrid);
        subdivisionX = newSx;
        subdivisionY = newSy;
        subdivision  = newSx;
        return true;
    }
};

// Bentuk sumber Output Masking (SourceType::OutputMask).
enum class MaskShape {
    Rectangle = 0,
    Circle = 1,
    // Legacy freeform polygon. Not offered in the UI anymore; old projects are
    // migrated to Rectangle (which now supports arbitrary polygon points).
    Pen = 2
};

// Pengaturan Output Masking. Bentuk didefinisikan dalam ruang lokal [0,1]^2
// lalu dipetakan ke Canvas Output memakai quad OutputTransform milik source.
// Rectangle memakai `points` sebagai polygon bebas (4 titik utama + titik
// tambahan hasil double-click pada tepi). Circle dirender sebagai elips.
struct OutputMaskSettings {
    MaskShape shape = MaskShape::Rectangle;
    bool invert = false;
    float feather = 0.0f; // piksel Canvas Output
    // Titik polygon lokal 0..1. Untuk Rectangle berisi minimal 4 titik sudut.
    std::vector<Point2D> points;

    void ResetRectPoints() {
        points = {
            Point2D(0.0f, 0.0f),
            Point2D(1.0f, 0.0f),
            Point2D(1.0f, 1.0f),
            Point2D(0.0f, 1.0f)
        };
    }

    // Legacy: dipakai oleh Freeform lama sebelum digabung ke Rectangle.
    void ResetPenPoints() {
        points = {
            Point2D(0.50f, 0.04f),
            Point2D(0.96f, 0.50f),
            Point2D(0.50f, 0.96f),
            Point2D(0.04f, 0.50f)
        };
    }

    void EnsureValid() {
        if (shape == MaskShape::Circle) return;
        if (points.size() < 3) {
            if (shape == MaskShape::Pen) ResetPenPoints();
            else ResetRectPoints();
        }
    }
};

struct CanvasSource {
    std::string id;
    std::string name;
    SourceType type = SourceType::Frame;
    std::string target_name; // e.g. Scene name or Source name
    bool visible = true;
    bool locked = false;

    // For SourceType::Canvas: pilih feed dari Virtual Canvas lain.
    CanvasFeed canvas_feed = CanvasFeed::Input;

    InputTransform input;
    TestCardSettings testcard;
    OutputMaskSettings output_mask;
    OutputTransform output;
};

struct VirtualCanvas {
    std::string id;
    std::string name;
    uint32_t width = 1920;
    uint32_t height = 1080;
    int projector_monitor = -1; // -1 = None, 0 = Monitor 1, 1 = Monitor 2, etc.
    bool window_projector_open = false;

    // Sources for this canvas:
    // Frames are in the upper zone, Input Sources in the lower zone
    std::vector<CanvasSource> sources;

    std::vector<CanvasSource*> GetFrames() {
        std::vector<CanvasSource*> frames;
        for (auto& s : sources) {
            if (IsFrameType(s.type)) {
                frames.push_back(&s);
            }
        }
        return frames;
    }

    std::vector<CanvasSource*> GetInputSources() {
        std::vector<CanvasSource*> inputs;
        for (auto& s : sources) {
            // Output Masking bukan sumber gambar: hanya memotong Canvas Output.
            if (!IsFrameType(s.type) && !IsOutputMaskType(s.type)) {
                inputs.push_back(&s);
            }
        }
        return inputs;
    }

    std::vector<CanvasSource*> GetOutputMasks() {
        std::vector<CanvasSource*> masks;
        for (auto& s : sources) {
            if (IsOutputMaskType(s.type)) {
                masks.push_back(&s);
            }
        }
        return masks;
    }
};

struct DisplayConfig {
    std::vector<VirtualCanvas> canvases;
    std::string active_canvas_id;
    bool snapping_enabled = true;
    float snap_distance = 10.0f;
    std::string last_export_dir;
};

} // namespace AeriaDisplay
