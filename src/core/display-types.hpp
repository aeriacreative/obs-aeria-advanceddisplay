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
    ObsSource = 4  // Specific OBS Source by Name (Lower Zone)
};

inline bool IsFrameType(SourceType type) {
    return type == SourceType::Frame;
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

    void RebuildGridPoints() {
        int cols = subdivisionX;
        int rows = subdivisionY;
        if (cols < 1) cols = 1;
        if (rows < 1) rows = 1;

        int colPts = cols + 1;
        int rowPts = rows + 1;
        grid_points.clear();
        grid_points.reserve(colPts * rowPts);

        // Bilinear interpolation across the 4 corners:
        // C0=TL, C1=TR, C2=BR, C3=BL
        for (int row = 0; row < rowPts; ++row) {
            float v = static_cast<float>(row) / static_cast<float>(rows);
            // Top to bottom interpolation along left and right edges
            Point2D leftEdge(
                corners[0].x * (1.0f - v) + corners[3].x * v,
                corners[0].y * (1.0f - v) + corners[3].y * v
            );
            Point2D rightEdge(
                corners[1].x * (1.0f - v) + corners[2].x * v,
                corners[1].y * (1.0f - v) + corners[2].y * v
            );

            for (int col = 0; col < colPts; ++col) {
                float u = static_cast<float>(col) / static_cast<float>(cols);
                Point2D p(
                    leftEdge.x * (1.0f - u) + rightEdge.x * u,
                    leftEdge.y * (1.0f - u) + rightEdge.y * u
                );
                grid_points.push_back(p);
            }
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

    InputTransform input;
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
            if (!IsFrameType(s.type)) {
                inputs.push_back(&s);
            }
        }
        return inputs;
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
