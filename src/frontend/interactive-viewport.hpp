#pragma once

#include <QWidget>
#include <QPointF>
#include <QRectF>
#include <QColor>
#include <QPixmap>
#include <QPointer>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include <obs.h>
#include "core/display-types.hpp"

class QWindow;

namespace AeriaDisplay {

class InteractiveViewport : public QWidget {
    Q_OBJECT

public:
    explicit InteractiveViewport(QWidget* parent = nullptr);
    ~InteractiveViewport() override;

    QPaintEngine* paintEngine() const override { return nullptr; }

    void SetZoom(float zoom);
    float GetZoom() const { return zoom_; }
    QPointF GetPanOffset() const { return pan_offset_; }
    void SetPanOffset(const QPointF& pan) { pan_offset_ = pan; SyncRenderState(); }
    void ZoomFit();
    void SetPresetScale(const QString& preset);

    void SetHandToolActive(bool active);
    bool IsHandToolActive() const { return is_hand_tool_mode_; }

    void RefreshTheme();
    void ShutdownDisplay();

signals:
    void ZoomChanged(float zoom);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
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
        MovePoints,
        MarqueeSelect
    };

    enum class HandleType {
        None,
        TL, T, TR, R, BR, B, BL, L, Rotate
    };

    struct RenderState {
        float zoom = 1.0f;
        float panX = 0.0f;
        float panY = 0.0f;
        float dpr = 1.0f;
        std::string selectedId;
        std::vector<std::string> selectedIds;
        std::vector<int> selectedCorners;
        std::vector<int> selectedGridPts;
        std::vector<int> selectedMaskPts;
        int activePin = -1;
        int activeGrid = -1;
        int activeMaskPoint = -1;
        bool marqueeActive = false;
        QRectF marqueeRect;
        CanvasViewTab activeTab = CanvasViewTab::Input;
        OutputEditMode editMode = OutputEditMode::Transform;
        bool snapEnabled = true;
        std::vector<float> snapX;
        std::vector<float> snapY;
        QColor workspaceBg = QColor(29, 32, 38);
        QColor canvasBorder = QColor(80, 86, 98);
        QColor selectRed = QColor(255, 0, 0);
        QColor cropGreen = QColor(0, 224, 64);
        QColor pinBlue = QColor(43, 92, 214);
        QColor badgeBg = QColor(24, 27, 34, 215);
        QColor badgeBorder = QColor(77, 84, 102);
        QColor badgeText = QColor(230, 232, 236);
    };

    struct CachedLabelTex {
        gs_texture_t* tex = nullptr;
        uint32_t w = 0;
        uint32_t h = 0;
    };

    QSize GetPixelSize() const;
    void EnsureWindowFilter();
    void CreateDisplay();
    void DestroyDisplay();
    void SyncRenderState();
    void DestroyLabelTexturesLocked();

    static void DrawCallback(void* param, uint32_t cx, uint32_t cy);
    void RenderOnGraphicsThread(uint32_t cx, uint32_t cy);
    CachedLabelTex& GetOrCreateLabelTexture(const std::string& key,
                                            const QString& text,
                                            int logicalW,
                                            int logicalH,
                                            float dpr,
                                            const QColor& bg,
                                            const QColor& border,
                                            const QColor& fg,
                                            bool circle = false);

    // Coordinate conversions (logical widget pixels <-> canvas pixels)
    QPointF CanvasToWidget(const QPointF& pt) const;
    QPointF WidgetToCanvas(const QPointF& pt) const;

    HandleType HitTestHandles(const QRectF& rect, const QPointF& canvasPos, float handleSize, bool allowRotate = false) const;
    HandleType HitTestInputHandles(const InputTransform& t, const QPointF& canvasPos, float handleSize, bool allowRotate) const;
    int HitTestCorners(const Point2D corners[4], const QPointF& canvasPos, float handleRadius) const;
    int HitTestGridPoints(const std::vector<Point2D>& pts, int sx, int sy, const QPointF& canvasPos, float handleRadius) const;
    int HitTestMaskPenPoints(const CanvasSource& src, const QPointF& canvasPos, float handleRadius) const;

    obs_display_t* display_ = nullptr;
    bool destroying_ = false;
    QPointer<QWindow> watched_window_;

    float zoom_ = 1.0f;
    QPointF pan_offset_ = QPointF(0, 0);

    bool is_space_down_ = false;
    bool is_hand_tool_mode_ = false;

    DragMode drag_mode_ = DragMode::None;
    HandleType active_handle_ = HandleType::None;
    int active_pin_index_ = -1;
    int active_grid_index_ = -1;
    int active_mask_point_index_ = -1;
    bool drag_undo_pushed_ = false;
    bool drag_moved_ = false;
    QPointF drag_start_widget_;
    QPointF drag_start_canvas_;
    QPointF drag_rotate_center_;
    float drag_start_angle_ = 0.0f;

    InputTransform orig_input_;
    OutputTransform orig_output_;
    OutputMaskSettings orig_output_mask_;
    std::vector<std::pair<std::string, InputTransform>> orig_multi_inputs_;
    std::vector<std::pair<std::string, OutputTransform>> orig_multi_outputs_;
    QRectF orig_group_bbox_;

    std::string last_point_source_id_;
    std::set<int> selected_corner_indices_;
    std::set<int> selected_grid_indices_;
    std::set<int> selected_mask_point_indices_;

    bool marquee_active_ = false;
    bool marquee_additive_ = false;
    bool marquee_toggle_ = false;
    QRectF marquee_rect_canvas_;
    std::vector<std::string> marquee_orig_ids_;
    std::set<int> marquee_orig_corners_;
    std::set<int> marquee_orig_grid_;

    std::string pending_click_deselect_id_;
    std::string pending_click_switch_id_;
    int pending_click_deselect_corner_ = -1;
    int pending_click_deselect_grid_ = -1;

    std::vector<float> active_snap_x_;
    std::vector<float> active_snap_y_;

    mutable std::mutex render_state_mutex_;
    RenderState render_state_;
    bool invalidate_label_cache_ = false;
    std::unordered_map<std::string, CachedLabelTex> label_textures_;
};

} // namespace AeriaDisplay
