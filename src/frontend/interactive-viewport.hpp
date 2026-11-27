#pragma once

#include <QWidget>
#include <QPointF>
#include <QTimer>
#include "core/display-types.hpp"

namespace AeriaDisplay {

class InteractiveViewport : public QWidget {
    Q_OBJECT

public:
    explicit InteractiveViewport(QWidget* parent = nullptr);
    ~InteractiveViewport() override = default;

    void SetZoom(float zoom);
    float GetZoom() const { return zoom_; }
    void ZoomFit();
    void SetPresetScale(const QString& preset);

    void SetHandToolActive(bool active);
    bool IsHandToolActive() const { return is_hand_tool_mode_; }

signals:
    void ZoomChanged(float zoom);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    enum class DragMode {
        None,
        Pan,
        MoveSource,
        ResizeHandle,
        MoveCornerPin,
        MoveGridPoint
    };

    enum class HandleType {
        None,
        TL, T, TR, R, BR, B, BL, L, Rotate
    };

    // Coordinate conversions
    QPointF CanvasToWidget(const QPointF& pt) const;
    QPointF WidgetToCanvas(const QPointF& pt) const;
    QRectF CanvasToWidget(const QRectF& r) const;
    QRectF WidgetToCanvas(const QRectF& r) const;

    void DrawInputCanvas(QPainter& p, VirtualCanvas* canvas, const QRectF& canvasWidgetRect);
    void DrawOutputCanvas(QPainter& p, VirtualCanvas* canvas, const QRectF& canvasWidgetRect);
    void DrawSnapLines(QPainter& p);

    HandleType HitTestHandles(const QRectF& rect, const QPointF& canvasPos, float handleSize, bool allowRotate = false) const;
    HandleType HitTestInputHandles(const InputTransform& t, const QPointF& canvasPos, float handleSize, bool allowRotate) const;
    int HitTestCorners(const Point2D corners[4], const QPointF& canvasPos, float handleRadius) const;
    int HitTestGridPoints(const std::vector<Point2D>& pts, int subdivision, const QPointF& canvasPos, float handleRadius) const;

    float zoom_ = 1.0f;
    QPointF pan_offset_ = QPointF(0, 0);

    bool is_space_down_ = false;
    bool is_hand_tool_mode_ = false;

    DragMode drag_mode_ = DragMode::None;
    HandleType active_handle_ = HandleType::None;
    int active_pin_index_ = -1;
    int active_grid_index_ = -1;
    bool drag_undo_pushed_ = false;
    QPointF drag_start_widget_;
    QPointF drag_start_canvas_;
    QPointF drag_rotate_center_;
    float drag_start_angle_ = 0.0f;

    InputTransform orig_input_;
    OutputTransform orig_output_;

    std::vector<float> active_snap_x_;
    std::vector<float> active_snap_y_;

    QTimer* refresh_timer_ = nullptr;
};

} // namespace AeriaDisplay
