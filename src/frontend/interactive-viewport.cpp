#include "interactive-viewport.hpp"
#include "core/display-model.hpp"
#include "render/canvas-source-obs.hpp"
#include "style-constants.hpp"
#include <QContextMenuEvent>
#include <QEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlatformSurfaceEvent>
#include <QWheelEvent>
#include <QWindow>
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <obs-frontend-api.h>
#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace AeriaDisplay {

namespace {
    constexpr float kDegToRad = 0.017453292519943295f;
    constexpr float kRadToDeg = 57.29577951308232f;
    constexpr float kRotateStalkPx = 22.0f;

    uint32_t ColorToObsAbgr(const QColor& c) {
        return static_cast<uint32_t>(c.red() & 0xFF)
             | (static_cast<uint32_t>(c.green() & 0xFF) << 8)
             | (static_cast<uint32_t>(c.blue() & 0xFF) << 16)
             | (static_cast<uint32_t>(c.alpha() & 0xFF) << 24);
    }

    vec4 ToVec4(const QColor& c, float alphaOverride = -1.0f) {
        vec4 v;
        float a = (alphaOverride >= 0.0f) ? alphaOverride : c.alphaF();
        vec4_set(&v, static_cast<float>(c.redF()), static_cast<float>(c.greenF()),
                 static_cast<float>(c.blueF()), a);
        return v;
    }

    QPointF RotateVec(const QPointF& v, float angleDeg) {
        if (std::fabs(angleDeg) < 0.001f) return v;
        float rad = angleDeg * kDegToRad;
        float c = std::cos(rad);
        float s = std::sin(rad);
        return QPointF(v.x() * c - v.y() * s, v.x() * s + v.y() * c);
    }

    QPointF CanvasToLocalInput(const InputTransform& t, const QPointF& canvasPt) {
        QPointF center(t.x + t.width * 0.5f, t.y + t.height * 0.5f);
        return RotateVec(canvasPt - center, -t.rotation);
    }

    bool IsCornerHandle(int handleInt) {
        return handleInt == 1 || handleInt == 3 || handleInt == 5 || handleInt == 7;
    }

    bool IsGridCornerIndex(int idx, int sub) {
        int count = sub + 1;
        return idx == 0 || idx == sub || idx == count * sub || idx == (count * count - 1);
    }

    void GetSourceNativeSize(const CanvasSource& src, const VirtualCanvas& ownerCanvas, float& outW, float& outH) {
        outW = static_cast<float>(ownerCanvas.width > 0 ? ownerCanvas.width : 1920);
        outH = static_cast<float>(ownerCanvas.height > 0 ? ownerCanvas.height : 1080);
        if (IsFrameType(src.type)) return;

        if (src.type == SourceType::Canvas) {
            if (!src.target_name.empty()) {
                VirtualCanvas subCanvas;
                if (DisplayModel::Instance().GetCanvasSnapshot(src.target_name, subCanvas) &&
                    subCanvas.width > 0 && subCanvas.height > 0) {
                    outW = static_cast<float>(subCanvas.width);
                    outH = static_cast<float>(subCanvas.height);
                }
            }
            return;
        }

        obs_source_t* s = nullptr;
        if (src.type == SourceType::ProgramOut) {
            s = obs_get_output_source(0);
            if (!s) s = obs_frontend_get_current_scene();
        } else if ((src.type == SourceType::Scene || src.type == SourceType::ObsSource) && !src.target_name.empty()) {
            s = obs_get_source_by_name(src.target_name.c_str());
        }
        if (s) {
            uint32_t w = obs_source_get_width(s);
            uint32_t h = obs_source_get_height(s);
            if (w > 0 && h > 0) {
                outW = static_cast<float>(w);
                outH = static_cast<float>(h);
            } else {
                obs_video_info ovi;
                if (obs_get_video_info(&ovi) && ovi.base_width > 0 && ovi.base_height > 0) {
                    outW = static_cast<float>(ovi.base_width);
                    outH = static_cast<float>(ovi.base_height);
                }
            }
            obs_source_release(s);
        }
    }

    void ComputeClampedCrop(const InputTransform& in, float nativeW, float nativeH,
                            float& cropL, float& cropT, float& cropR, float& cropB,
                            float& croppedW, float& croppedH) {
        cropL = std::clamp(in.crop_left, 0.0f, std::max(0.0f, nativeW - 1.0f));
        cropT = std::clamp(in.crop_top, 0.0f, std::max(0.0f, nativeH - 1.0f));
        cropR = std::clamp(in.crop_right, 0.0f, std::max(0.0f, nativeW - cropL - 1.0f));
        cropB = std::clamp(in.crop_bottom, 0.0f, std::max(0.0f, nativeH - cropT - 1.0f));
        croppedW = std::max(1.0f, nativeW - cropL - cropR);
        croppedH = std::max(1.0f, nativeH - cropT - cropB);
    }

    struct SnapTargets {
        std::vector<float> x;
        std::vector<float> y;
    };

    SnapTargets CollectSnapTargets(VirtualCanvas* canvas, CanvasViewTab tab, const std::string& excludeId) {
        SnapTargets t;
        if (!canvas) return t;

        float cw = static_cast<float>(canvas->width);
        float ch = static_cast<float>(canvas->height);
        t.x = {0.0f, cw * 0.5f, cw};
        t.y = {0.0f, ch * 0.5f, ch};

        for (const auto& s : canvas->sources) {
            if (s.id == excludeId || !s.visible) continue;
            if (tab == CanvasViewTab::Input) {
                t.x.push_back(s.input.x);
                t.x.push_back(s.input.x + s.input.width * 0.5f);
                t.x.push_back(s.input.x + s.input.width);
                t.y.push_back(s.input.y);
                t.y.push_back(s.input.y + s.input.height * 0.5f);
                t.y.push_back(s.input.y + s.input.height);
            } else if (IsFrameType(s.type)) {
                float minX = s.output.corners[0].x, maxX = minX;
                float minY = s.output.corners[0].y, maxY = minY;
                for (int i = 0; i < 4; ++i) {
                    t.x.push_back(s.output.corners[i].x);
                    t.y.push_back(s.output.corners[i].y);
                    minX = std::min(minX, s.output.corners[i].x);
                    maxX = std::max(maxX, s.output.corners[i].x);
                    minY = std::min(minY, s.output.corners[i].y);
                    maxY = std::max(maxY, s.output.corners[i].y);
                }
                t.x.push_back((minX + maxX) * 0.5f);
                t.y.push_back((minY + maxY) * 0.5f);
            }
        }
        return t;
    }

    bool FindBestSnapDelta(const std::vector<float>& anchors,
                           const std::vector<float>& targets,
                           float threshold,
                           float& outDelta,
                           float& outMatchedLine) {
        float bestAbs = threshold;
        bool found = false;
        for (float a : anchors) {
            for (float tgt : targets) {
                float diff = tgt - a;
                float ad = std::fabs(diff);
                if (ad < bestAbs) {
                    bestAbs = ad;
                    outDelta = diff;
                    outMatchedLine = tgt;
                    found = true;
                }
            }
        }
        return found;
    }

    // ─── GPU Vector Overlay Helpers (runs strictly on obs_graphics_thread) ──

    void DrawSolidRectGPU(float x, float y, float w, float h, const QColor& c, float alphaOverride = -1.0f) {
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");
        vec4 col = ToVec4(c, alphaOverride);
        if (colorParam) gs_effect_set_vec4(colorParam, &col);

        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            gs_vertex2f(x, y);
            gs_vertex2f(x + w, y);
            gs_vertex2f(x, y + h);

            gs_vertex2f(x + w, y);
            gs_vertex2f(x + w, y + h);
            gs_vertex2f(x, y + h);
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawSolidQuadGPU(const QPointF pts[4], const QColor& c, float alphaOverride = -1.0f) {
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");
        vec4 col = ToVec4(c, alphaOverride);
        if (colorParam) gs_effect_set_vec4(colorParam, &col);

        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            gs_vertex2f(static_cast<float>(pts[0].x()), static_cast<float>(pts[0].y()));
            gs_vertex2f(static_cast<float>(pts[1].x()), static_cast<float>(pts[1].y()));
            gs_vertex2f(static_cast<float>(pts[3].x()), static_cast<float>(pts[3].y()));

            gs_vertex2f(static_cast<float>(pts[1].x()), static_cast<float>(pts[1].y()));
            gs_vertex2f(static_cast<float>(pts[2].x()), static_cast<float>(pts[2].y()));
            gs_vertex2f(static_cast<float>(pts[3].x()), static_cast<float>(pts[3].y()));
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawLineGPU(const QPointF& a, const QPointF& b, float thickness, const QColor& c, float alphaOverride = -1.0f) {
        double dx = b.x() - a.x();
        double dy = b.y() - a.y();
        double len = std::hypot(dx, dy);
        if (len < 1e-4) return;

        double nx = (-dy / len) * (thickness * 0.5);
        double ny = (dx / len) * (thickness * 0.5);

        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");
        vec4 col = ToVec4(c, alphaOverride);
        if (colorParam) gs_effect_set_vec4(colorParam, &col);

        float x0 = static_cast<float>(a.x() + nx), y0 = static_cast<float>(a.y() + ny);
        float x1 = static_cast<float>(b.x() + nx), y1 = static_cast<float>(b.y() + ny);
        float x2 = static_cast<float>(b.x() - nx), y2 = static_cast<float>(b.y() - ny);
        float x3 = static_cast<float>(a.x() - nx), y3 = static_cast<float>(a.y() - ny);

        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            gs_vertex2f(x0, y0);
            gs_vertex2f(x1, y1);
            gs_vertex2f(x3, y3);

            gs_vertex2f(x1, y1);
            gs_vertex2f(x2, y2);
            gs_vertex2f(x3, y3);
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawDashedLineGPU(const QPointF& a, const QPointF& b, float thickness,
                           float dashLen, float gapLen, const QColor& c, float alphaOverride = -1.0f) {
        double dx = b.x() - a.x();
        double dy = b.y() - a.y();
        double total = std::hypot(dx, dy);
        if (total < 1e-4) return;

        double ux = dx / total;
        double uy = dy / total;
        double step = dashLen + gapLen;
        if (step <= 0.1) step = 8.0;

        for (double pos = 0.0; pos < total; pos += step) {
            double endPos = std::min(total, pos + dashLen);
            QPointF p0(a.x() + ux * pos, a.y() + uy * pos);
            QPointF p1(a.x() + ux * endPos, a.y() + uy * endPos);
            DrawLineGPU(p0, p1, thickness, c, alphaOverride);
        }
    }

    void DrawCircleGPU(const QPointF& center, float radius, const QColor& fillCol, const QColor& borderCol, float borderThick) {
        constexpr int kSegs = 18;
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");

        if (borderThick > 0.0f) {
            vec4 bVec = ToVec4(borderCol);
            if (colorParam) gs_effect_set_vec4(colorParam, &bVec);
            float outerR = radius + borderThick * 0.5f;
            while (gs_effect_loop(solid, "Solid")) {
                gs_render_start(true);
                for (int i = 0; i < kSegs; ++i) {
                    float a0 = (2.0f * 3.14159265f * i) / kSegs;
                    float a1 = (2.0f * 3.14159265f * (i + 1)) / kSegs;
                    gs_vertex2f(static_cast<float>(center.x()), static_cast<float>(center.y()));
                    gs_vertex2f(static_cast<float>(center.x()) + std::cos(a0) * outerR,
                                static_cast<float>(center.y()) + std::sin(a0) * outerR);
                    gs_vertex2f(static_cast<float>(center.x()) + std::cos(a1) * outerR,
                                static_cast<float>(center.y()) + std::sin(a1) * outerR);
                }
                gs_render_stop(GS_TRIS);
            }
        }

        vec4 fVec = ToVec4(fillCol);
        if (colorParam) gs_effect_set_vec4(colorParam, &fVec);
        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            for (int i = 0; i < kSegs; ++i) {
                float a0 = (2.0f * 3.14159265f * i) / kSegs;
                float a1 = (2.0f * 3.14159265f * (i + 1)) / kSegs;
                gs_vertex2f(static_cast<float>(center.x()), static_cast<float>(center.y()));
                gs_vertex2f(static_cast<float>(center.x()) + std::cos(a0) * radius,
                            static_cast<float>(center.y()) + std::sin(a0) * radius);
                gs_vertex2f(static_cast<float>(center.x()) + std::cos(a1) * radius,
                            static_cast<float>(center.y()) + std::sin(a1) * radius);
            }
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawObsSelectionBoxGPU(const QRectF& rect,
                                const InputTransform* cropInfo,
                                bool locked,
                                bool allowRotate,
                                float pxToCanvas,
                                const QColor& selectRed,
                                const QColor& cropGreen) {
        float cropL = cropInfo ? (cropInfo->flip_h ? cropInfo->crop_right : cropInfo->crop_left) : 0.0f;
        float cropR = cropInfo ? (cropInfo->flip_h ? cropInfo->crop_left : cropInfo->crop_right) : 0.0f;
        float cropT = cropInfo ? (cropInfo->flip_v ? cropInfo->crop_bottom : cropInfo->crop_top) : 0.0f;
        float cropB = cropInfo ? (cropInfo->flip_v ? cropInfo->crop_top : cropInfo->crop_bottom) : 0.0f;

        QColor boxCol = selectRed;
        if (locked) {
            boxCol = QColor(selectRed.red() * 3 / 5, selectRed.green() + 60, selectRed.blue() + 60, 190);
        }

        float lineThick = 1.6f * pxToCanvas;
        float cropThick = 2.2f * pxToCanvas;
        float dashLen = 6.0f * pxToCanvas;
        float gapLen = 4.0f * pxToCanvas;

        auto drawEdge = [&](const QPointF& a, const QPointF& b, bool cropped) {
            if (cropped && !locked) {
                DrawDashedLineGPU(a, b, cropThick, dashLen, gapLen, cropGreen, 1.0f);
            } else if (locked) {
                DrawDashedLineGPU(a, b, lineThick, dashLen, gapLen, boxCol, 0.85f);
            } else {
                DrawLineGPU(a, b, lineThick, boxCol, 1.0f);
            }
        };

        drawEdge(rect.topLeft(), rect.topRight(), cropT > 0.5f);
        drawEdge(rect.topRight(), rect.bottomRight(), cropR > 0.5f);
        drawEdge(rect.bottomRight(), rect.bottomLeft(), cropB > 0.5f);
        drawEdge(rect.bottomLeft(), rect.topLeft(), cropL > 0.5f);

        if (locked) return;

        float hs = 7.0f * pxToCanvas;
        float bdr = 1.0f * pxToCanvas;
        QColor handleBorder(25, 0, 0);
        auto drawHandle = [&](double x, double y) {
            DrawSolidRectGPU(static_cast<float>(x) - hs * 0.5f - bdr * 0.5f,
                             static_cast<float>(y) - hs * 0.5f - bdr * 0.5f,
                             hs + bdr, hs + bdr, handleBorder, 1.0f);
            DrawSolidRectGPU(static_cast<float>(x) - hs * 0.5f,
                             static_cast<float>(y) - hs * 0.5f,
                             hs, hs, selectRed, 1.0f);
        };

        drawHandle(rect.left(), rect.top());
        drawHandle(rect.center().x(), rect.top());
        drawHandle(rect.right(), rect.top());
        drawHandle(rect.right(), rect.center().y());
        drawHandle(rect.right(), rect.bottom());
        drawHandle(rect.center().x(), rect.bottom());
        drawHandle(rect.left(), rect.bottom());
        drawHandle(rect.left(), rect.center().y());

        if (allowRotate) {
            QPointF topMid(rect.center().x(), rect.top());
            QPointF rotCenter(rect.center().x(), rect.top() - kRotateStalkPx * pxToCanvas);
            DrawLineGPU(topMid, rotCenter, lineThick, selectRed, 1.0f);
            DrawCircleGPU(rotCenter, 4.5f * pxToCanvas, selectRed, handleBorder, bdr);
        }
    }
}

InteractiveViewport::InteractiveViewport(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);

    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);

    SyncRenderState();

    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, [this](const std::string&) {
        ZoomFit();
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SourceTransformChanged, this, [this](const std::string&) {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SourceListChanged, this, [this]() {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::ConfigChanged, this, [this]() {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::TabChanged, this, [this](CanvasViewTab) {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::EditModeChanged, this, [this](OutputEditMode) {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, [this](const std::string&) {
        SyncRenderState();
    });
}

InteractiveViewport::~InteractiveViewport() {
    ShutdownDisplay();
}

void InteractiveViewport::DestroyLabelTexturesLocked() {
    for (auto& kv : label_textures_) {
        if (kv.second.tex) {
            gs_texture_destroy(kv.second.tex);
            kv.second.tex = nullptr;
        }
    }
    label_textures_.clear();
}

void InteractiveViewport::DestroyDisplay() {
    if (display_) {
        obs_display_remove_draw_callback(display_, DrawCallback, this);
        obs_display_destroy(display_);
        display_ = nullptr;
    }

    if (!label_textures_.empty()) {
        obs_enter_graphics();
        DestroyLabelTexturesLocked();
        obs_leave_graphics();
    }
}

void InteractiveViewport::ShutdownDisplay() {
    destroying_ = true;
    if (watched_window_) {
        watched_window_->removeEventFilter(this);
        disconnect(watched_window_, nullptr, this, nullptr);
        watched_window_.clear();
    }
    DestroyDisplay();
}

QSize InteractiveViewport::GetPixelSize() const {
    qreal dpr = devicePixelRatioF();
    return QSize(std::max(1, static_cast<int>(std::round(width() * dpr))),
                 std::max(1, static_cast<int>(std::round(height() * dpr))));
}

void InteractiveViewport::EnsureWindowFilter() {
    if (destroying_) return;

    QWindow* wh = windowHandle();
    if (!wh) {
        winId();
        wh = windowHandle();
    }
    if (!wh || wh == watched_window_) return;

    if (watched_window_) {
        watched_window_->removeEventFilter(this);
        disconnect(watched_window_, nullptr, this, nullptr);
    }
    watched_window_ = wh;
    wh->installEventFilter(this);

    connect(wh, &QWindow::visibleChanged, this, [this](bool visible) {
        if (destroying_) return;
        if (visible && !display_) {
            CreateDisplay();
        } else if (display_) {
            obs_display_set_enabled(display_, visible);
            if (visible && width() > 0 && height() > 0) {
                QSize ps = GetPixelSize();
                obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
                SyncRenderState();
            }
        }
    });
    connect(wh, &QWindow::screenChanged, this, [this](QScreen*) {
        if (destroying_) return;
        if (display_ && width() > 0 && height() > 0) {
            QSize ps = GetPixelSize();
            obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
            obs_display_update_color_space(display_);
        }
        SyncRenderState();
    });
}

void InteractiveViewport::CreateDisplay() {
    if (display_ || destroying_ || !isVisible() || width() <= 0 || height() <= 0) {
        return;
    }

    EnsureWindowFilter();
    QWindow* wh = windowHandle();
    if (!wh || !wh->isExposed()) {
        return;
    }

    WId wid = winId();
    if (!wid) {
        return;
    }

    SyncRenderState();
    uint32_t bgCol = 0;
    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        bgCol = ColorToObsAbgr(render_state_.workspaceBg);
    }

    QSize ps = GetPixelSize();
    gs_init_data info = {};
    info.cx = static_cast<uint32_t>(ps.width());
    info.cy = static_cast<uint32_t>(ps.height());
    info.format = GS_BGRA;
    info.zsformat = GS_ZS_NONE;
    info.num_backbuffers = 2;
#ifdef _WIN32
    info.window.hwnd = reinterpret_cast<HWND>(wid);
#elif __APPLE__
    info.window.view = reinterpret_cast<id>(wid);
#else
    info.window.id = wid;
#endif

    display_ = obs_display_create(&info, bgCol);
    if (display_) {
        obs_display_add_draw_callback(display_, DrawCallback, this);
        obs_display_set_enabled(display_, isVisible() && wh->isExposed());
    }
}

void InteractiveViewport::SyncRenderState() {
    const QPalette pal = palette();
    const QColor winCol = pal.color(QPalette::Window);
    const bool isLight = (winCol.lightness() > 128);
    QColor workBg = isLight ? winCol.darker(108) : winCol.darker(125);
    QColor borderCol = pal.color(QPalette::Mid);
    QColor baseCol = pal.color(QPalette::Base);
    QColor badgeBg(baseCol.red(), baseCol.green(), baseCol.blue(), 220);
    QColor badgeText = pal.color(QPalette::Text);

    QColor selRed, cropGreen, pinBlue;
    GetObsAccessibilityColors(selRed, cropGreen, pinBlue);

    bool bgChanged = false;
    uint32_t newBgAbgr = ColorToObsAbgr(workBg);

    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        bgChanged = (render_state_.workspaceBg != workBg);
        render_state_.zoom = zoom_;
        render_state_.panX = static_cast<float>(pan_offset_.x());
        render_state_.panY = static_cast<float>(pan_offset_.y());
        render_state_.dpr = static_cast<float>(std::max(1.0, devicePixelRatioF()));
        render_state_.selectedId = DisplayModel::Instance().GetSelectedSourceId();
        render_state_.activeTab = DisplayModel::Instance().GetActiveTab();
        render_state_.editMode = DisplayModel::Instance().GetEditMode();
        render_state_.snapEnabled = DisplayModel::Instance().IsSnappingEnabled();
        render_state_.snapX = active_snap_x_;
        render_state_.snapY = active_snap_y_;
        render_state_.workspaceBg = workBg;
        render_state_.canvasBorder = borderCol;
        render_state_.selectRed = selRed;
        render_state_.cropGreen = cropGreen;
        render_state_.pinBlue = pinBlue;
        render_state_.badgeBg = badgeBg;
        render_state_.badgeBorder = borderCol;
        render_state_.badgeText = badgeText;
    }

    if (bgChanged && display_) {
        obs_display_set_background_color(display_, newBgAbgr);
    }
}

void InteractiveViewport::RefreshTheme() {
    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        invalidate_label_cache_ = true;
    }
    SyncRenderState();
}

void InteractiveViewport::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    EnsureWindowFilter();
    CreateDisplay();
    if (display_) {
        obs_display_set_enabled(display_, true);
        if (width() > 0 && height() > 0) {
            QSize ps = GetPixelSize();
            obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
        }
    }
    RefreshTheme();
}

void InteractiveViewport::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (display_) {
        obs_display_set_enabled(display_, false);
    }
}

void InteractiveViewport::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    EnsureWindowFilter();
    CreateDisplay();
}

void InteractiveViewport::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    if (display_) {
        obs_display_update_color_space(display_);
    }
}

void InteractiveViewport::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    EnsureWindowFilter();
    if (!display_) {
        CreateDisplay();
    } else if (isVisible() && width() > 0 && height() > 0) {
        QWindow* wh = windowHandle();
        if (wh && wh->isExposed()) {
            QSize ps = GetPixelSize();
            obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
        }
    }
    if (zoom_ <= 1.0f && drag_mode_ == DragMode::None) {
        ZoomFit();
    } else {
        SyncRenderState();
    }
}

void InteractiveViewport::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
        RefreshTheme();
    }
}

bool InteractiveViewport::eventFilter(QObject* watched, QEvent* event) {
    if (watched == watched_window_ && !destroying_) {
        if (event->type() == QEvent::Expose) {
            if (watched_window_ && watched_window_->isExposed()) {
                if (!display_) {
                    CreateDisplay();
                } else {
                    obs_display_set_enabled(display_, isVisible());
                    if (isVisible() && width() > 0 && height() > 0) {
                        QSize ps = GetPixelSize();
                        obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
                    }
                }
            } else if (display_) {
                obs_display_set_enabled(display_, false);
            }
        } else if (event->type() == QEvent::PlatformSurface) {
            auto* surfEvent = static_cast<QPlatformSurfaceEvent*>(event);
            if (surfEvent->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                DestroyDisplay();
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool InteractiveViewport::nativeEvent(const QByteArray&, void* message, qintptr* result) {
#ifdef _WIN32
    const MSG* msg = static_cast<const MSG*>(message);
    if (msg) {
        if (msg->message == WM_ERASEBKGND) {
            if (!display_) {
                RECT rc;
                GetClientRect(msg->hwnd, &rc);
                QColor bg;
                {
                    std::lock_guard<std::mutex> lock(render_state_mutex_);
                    bg = render_state_.workspaceBg;
                }
                HBRUSH br = CreateSolidBrush(RGB(bg.red(), bg.green(), bg.blue()));
                if (br) {
                    FillRect(reinterpret_cast<HDC>(msg->wParam), &rc, br);
                    DeleteObject(br);
                }
            }
            if (result) *result = 1;
            return true;
        }
        if (msg->message == WM_DISPLAYCHANGE && display_) {
            obs_display_update_color_space(display_);
        }
    }
#else
    (void)message;
    (void)result;
#endif
    return false;
}

InteractiveViewport::CachedLabelTex& InteractiveViewport::GetOrCreateLabelTexture(
    const std::string& key,
    const QString& text,
    int logicalW,
    int logicalH,
    float dpr,
    const QColor& bg,
    const QColor& border,
    const QColor& fg,
    bool circle)
{
    auto it = label_textures_.find(key);
    if (it != label_textures_.end() && it->second.tex) {
        return it->second;
    }

    uint32_t pw = static_cast<uint32_t>(std::max(4, static_cast<int>(std::round(logicalW * dpr))));
    uint32_t ph = static_cast<uint32_t>(std::max(4, static_cast<int>(std::round(logicalH * dpr))));

    QImage img(static_cast<int>(pw), static_cast<int>(ph), QImage::Format_RGBA8888);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.scale(dpr, dpr);

    QRectF r(0.75, 0.75, logicalW - 1.5, logicalH - 1.5);
    p.setBrush(bg);
    p.setPen(QPen(border, 1.2));
    if (circle) {
        p.drawEllipse(r);
    } else {
        p.drawRoundedRect(r, 3.0, 3.0);
    }

    p.setPen(fg);
    QFont f = font();
    f.setBold(true);
    f.setPointSizeF(circle ? 7.5 : 8.5);
    p.setFont(f);
    p.drawText(QRectF(0, 0, logicalW, logicalH), Qt::AlignCenter, text);
    p.end();

    const uint8_t* dataPtr = img.constBits();
    CachedLabelTex entry;
    entry.tex = gs_texture_create(pw, ph, GS_RGBA, 1, &dataPtr, 0);
    entry.w = pw;
    entry.h = ph;
    label_textures_[key] = entry;
    return label_textures_[key];
}

void InteractiveViewport::DrawCallback(void* param, uint32_t cx, uint32_t cy) {
    auto* self = static_cast<InteractiveViewport*>(param);
    if (self && !self->destroying_) {
        self->RenderOnGraphicsThread(cx, cy);
    }
}

void InteractiveViewport::RenderOnGraphicsThread(uint32_t cx, uint32_t cy) {
    if (cx == 0 || cy == 0) return;

    RenderState st;
    bool needCacheClear = false;
    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        st = render_state_;
        needCacheClear = invalidate_label_cache_;
        invalidate_label_cache_ = false;
    }

    if (needCacheClear) {
        DestroyLabelTexturesLocked();
    }

    gs_ortho(0.0f, static_cast<float>(cx), 0.0f, static_cast<float>(cy), -100.0f, 100.0f);

    gs_blend_state_push();
    gs_reset_blend_state();

    auto* activePtr = DisplayModel::Instance().GetActiveCanvas();
    VirtualCanvas canvas;
    if (!activePtr || !DisplayModel::Instance().GetCanvasSnapshot(activePtr->id, canvas)) {
        auto& emptyTex = GetOrCreateLabelTexture(
            "__no_canvas__", "No Virtual Canvas — Click '+' to create one",
            320, 34, st.dpr, st.badgeBg, st.badgeBorder, st.badgeText, false);
        if (emptyTex.tex) {
            gs_effect_t* defFx = obs_get_base_effect(OBS_EFFECT_DEFAULT);
            if (defFx) {
                gs_matrix_push();
                gs_matrix_translate3f((cx - emptyTex.w) * 0.5f, (cy - emptyTex.h) * 0.5f, 0.0f);
                gs_eparam_t* imgParam = gs_effect_get_param_by_name(defFx, "image");
                if (imgParam) gs_effect_set_texture(imgParam, emptyTex.tex);
                while (gs_effect_loop(defFx, "Draw")) {
                    gs_draw_sprite(emptyTex.tex, 0, emptyTex.w, emptyTex.h);
                }
                gs_matrix_pop();
            }
        }
        gs_blend_state_pop();
        return;
    }

    float cw = static_cast<float>(canvas.width > 0 ? canvas.width : 1920);
    float ch = static_cast<float>(canvas.height > 0 ? canvas.height : 1080);
    float pxToCanvas = 1.0f / std::max(0.05f, st.zoom);
    float invDprZoom = 1.0f / std::max(0.05f, st.zoom * st.dpr);

    auto drawSpriteLabel = [&](const std::string& key, const QString& text, const QPointF& centerCanvas,
                               int logW, int logH, const QColor& bg, const QColor& bdr, const QColor& fg, bool circle) {
        auto& texEntry = GetOrCreateLabelTexture(key, text, logW, logH, st.dpr, bg, bdr, fg, circle);
        if (!texEntry.tex) return;
        gs_effect_t* defFx = obs_get_base_effect(OBS_EFFECT_DEFAULT);
        if (!defFx) return;

        gs_matrix_push();
        gs_matrix_translate3f(static_cast<float>(centerCanvas.x()) - (logW * 0.5f) * pxToCanvas,
                              static_cast<float>(centerCanvas.y()) - (logH * 0.5f) * pxToCanvas, 0.0f);
        gs_matrix_scale3f(invDprZoom, invDprZoom, 1.0f);
        gs_eparam_t* imgParam = gs_effect_get_param_by_name(defFx, "image");
        if (imgParam) gs_effect_set_texture(imgParam, texEntry.tex);
        while (gs_effect_loop(defFx, "Draw")) {
            gs_draw_sprite(texEntry.tex, 0, texEntry.w, texEntry.h);
        }
        gs_matrix_pop();
    };

    gs_matrix_push();
    gs_matrix_translate3f(st.panX * st.dpr, st.panY * st.dpr, 0.0f);
    gs_matrix_scale3f(st.zoom * st.dpr, st.zoom * st.dpr, 1.0f);

    // 1. Pure black canvas background (OBS Preview style)
    DrawSolidRectGPU(0.0f, 0.0f, cw, ch, QColor(0, 0, 0), 1.0f);

    // 2. Render GPU Video Composition via OBS Graphics Pipeline (no CPU readback)
    if (!canvas.sources.empty()) {
        if (st.activeTab == CanvasViewTab::Input) {
            CanvasSourceObs::RenderCanvasInputPreview(canvas.id);
        } else {
            CanvasSourceObs::RenderCanvasOutputPreview(canvas.id, canvas.width, canvas.height);
        }
    }

    gs_reset_blend_state();

    // 3. Neutral canvas boundary frame (no bright red outer border)
    float bdrThick = 1.0f * pxToCanvas;
    DrawLineGPU(QPointF(0, 0), QPointF(cw, 0), bdrThick, st.canvasBorder, 0.9f);
    DrawLineGPU(QPointF(cw, 0), QPointF(cw, ch), bdrThick, st.canvasBorder, 0.9f);
    DrawLineGPU(QPointF(cw, ch), QPointF(0, ch), bdrThick, st.canvasBorder, 0.9f);
    DrawLineGPU(QPointF(0, ch), QPointF(0, 0), bdrThick, st.canvasBorder, 0.9f);

    // 4. Vector UI Overlays (Frames, OBS Transform Box, Crop Lines, Rotate Handle, Edit Point Pins)
    auto frames = canvas.GetFrames();
    if (st.activeTab == CanvasViewTab::Input) {
        const CanvasSource* selectedInput = nullptr;
        auto inputs = canvas.GetInputSources();
        for (auto* src : inputs) {
            if (src && src->visible && src->id == st.selectedId) {
                selectedInput = src;
                break;
            }
        }

        for (auto* frame : frames) {
            if (!frame || !frame->visible) continue;
            bool isSel = (frame->id == st.selectedId);
            QRectF fr(frame->input.x, frame->input.y, frame->input.width, frame->input.height);

            DrawSolidRectGPU(static_cast<float>(fr.x()), static_cast<float>(fr.y()),
                             static_cast<float>(fr.width()), static_cast<float>(fr.height()),
                             QColor(255, 255, 255), isSel ? 0.07f : 0.03f);

            if (!isSel) {
                float ut = 1.2f * pxToCanvas;
                DrawLineGPU(fr.topLeft(), fr.topRight(), ut, st.canvasBorder, 0.95f);
                DrawLineGPU(fr.topRight(), fr.bottomRight(), ut, st.canvasBorder, 0.95f);
                DrawLineGPU(fr.bottomRight(), fr.bottomLeft(), ut, st.canvasBorder, 0.95f);
                DrawLineGPU(fr.bottomLeft(), fr.topLeft(), ut, st.canvasBorder, 0.95f);
            }

            QString labelText = QString::fromStdString(frame->name);
            if (frame->locked) labelText += " *";
            std::string key = "frm_" + frame->id + "_" + labelText.toStdString() + "_" + (isSel ? "s" : "u");
            drawSpriteLabel(key, labelText, fr.center(), 108, 24,
                            st.badgeBg, isSel ? st.selectRed : st.badgeBorder, st.badgeText, false);

            if (isSel) {
                DrawObsSelectionBoxGPU(fr, nullptr, frame->locked, false, pxToCanvas, st.selectRed, st.cropGreen);
            }
        }

        if (selectedInput) {
            gs_matrix_push();
            float cxSrc = selectedInput->input.x + selectedInput->input.width * 0.5f;
            float cySrc = selectedInput->input.y + selectedInput->input.height * 0.5f;
            gs_matrix_translate3f(cxSrc, cySrc, 0.0f);
            if (std::fabs(selectedInput->input.rotation) > 0.01f) {
                gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, RAD(selectedInput->input.rotation));
            }
            QRectF localRect(-selectedInput->input.width * 0.5f, -selectedInput->input.height * 0.5f,
                             selectedInput->input.width, selectedInput->input.height);
            DrawObsSelectionBoxGPU(localRect, &selectedInput->input, selectedInput->locked, true,
                                   pxToCanvas, st.selectRed, st.cropGreen);
            gs_matrix_pop();
        }
    } else {
        // Canvas Output overlays
        for (auto* frame : frames) {
            if (!frame || !frame->visible) continue;
            bool isSel = (frame->id == st.selectedId);

            QPointF cPts[4];
            QPointF center(0, 0);
            float minX = frame->output.corners[0].x, maxX = minX;
            float minY = frame->output.corners[0].y, maxY = minY;
            for (int i = 0; i < 4; ++i) {
                cPts[i] = QPointF(frame->output.corners[i].x, frame->output.corners[i].y);
                center += cPts[i];
                minX = std::min(minX, frame->output.corners[i].x);
                maxX = std::max(maxX, frame->output.corners[i].x);
                minY = std::min(minY, frame->output.corners[i].y);
                maxY = std::max(maxY, frame->output.corners[i].y);
            }
            center *= 0.25;

            DrawSolidQuadGPU(cPts, QColor(255, 255, 255), isSel ? 0.05f : 0.025f);

            QColor outlineCol = isSel ? st.selectRed : st.canvasBorder;
            float outThick = (isSel ? 1.8f : 1.2f) * pxToCanvas;
            for (int i = 0; i < 4; ++i) {
                if (frame->locked && isSel) {
                    DrawDashedLineGPU(cPts[i], cPts[(i + 1) % 4], outThick, 6.0f * pxToCanvas, 4.0f * pxToCanvas, outlineCol, 0.85f);
                } else {
                    DrawLineGPU(cPts[i], cPts[(i + 1) % 4], outThick, outlineCol, 1.0f);
                }
            }

            if (frame->output.subdivision > 1) {
                int sub = frame->output.subdivision;
                int count = sub + 1;
                if (static_cast<int>(frame->output.grid_points.size()) == count * count) {
                    float gThick = 1.0f * pxToCanvas;
                    float gd = 5.0f * pxToCanvas, gg = 4.0f * pxToCanvas;
                    for (int r = 0; r < count; ++r) {
                        for (int c = 0; c < count - 1; ++c) {
                            QPointF p1(frame->output.grid_points[r * count + c].x, frame->output.grid_points[r * count + c].y);
                            QPointF p2(frame->output.grid_points[r * count + c + 1].x, frame->output.grid_points[r * count + c + 1].y);
                            DrawDashedLineGPU(p1, p2, gThick, gd, gg, st.badgeText, 0.45f);
                        }
                    }
                    for (int c = 0; c < count; ++c) {
                        for (int r = 0; r < count - 1; ++r) {
                            QPointF p1(frame->output.grid_points[r * count + c].x, frame->output.grid_points[r * count + c].y);
                            QPointF p2(frame->output.grid_points[(r + 1) * count + c].x, frame->output.grid_points[(r + 1) * count + c].y);
                            DrawDashedLineGPU(p1, p2, gThick, gd, gg, st.badgeText, 0.45f);
                        }
                    }
                }
            }

            QString labelText = QString::fromStdString(frame->name);
            if (frame->locked) labelText += " *";
            std::string key = "out_" + frame->id + "_" + labelText.toStdString() + "_" + (isSel ? "s" : "u");
            drawSpriteLabel(key, labelText, center, 108, 24,
                            st.badgeBg, isSel ? st.selectRed : st.badgeBorder, st.badgeText, false);

            if (isSel) {
                if (st.editMode == OutputEditMode::EditPoint) {
                    if (!frame->locked) {
                        if (frame->output.subdivision > 1) {
                            int sub = frame->output.subdivision;
                            int total = static_cast<int>(frame->output.grid_points.size());
                            for (int idx = 0; idx < total; ++idx) {
                                if (IsGridCornerIndex(idx, sub)) continue;
                                QPointF gpt(frame->output.grid_points[idx].x, frame->output.grid_points[idx].y);
                                DrawCircleGPU(gpt, 4.5f * pxToCanvas, st.badgeBg, st.badgeText, 1.2f * pxToCanvas);
                            }
                        }

                        for (int i = 0; i < 4; ++i) {
                            std::string pKey = "pin_" + std::to_string(i + 1);
                            drawSpriteLabel(pKey, QString::number(i + 1), cPts[i], 18, 18,
                                            st.pinBlue, QColor(255, 255, 255), QColor(255, 255, 255), true);
                        }
                    }
                } else {
                    QRectF bbox(minX, minY, maxX - minX, maxY - minY);
                    DrawObsSelectionBoxGPU(bbox, nullptr, frame->locked, true, pxToCanvas, st.selectRed, st.cropGreen);
                }
            }
        }
    }

    // 5. Smart Snap Guides across visible viewport area
    if (st.snapEnabled && (!st.snapX.empty() || !st.snapY.empty())) {
        float visMinX = -st.panX * pxToCanvas;
        float visMaxX = visMinX + (static_cast<float>(cx) / st.dpr) * pxToCanvas;
        float visMinY = -st.panY * pxToCanvas;
        float visMaxY = visMinY + (static_cast<float>(cy) / st.dpr) * pxToCanvas;
        float sThick = 1.2f * pxToCanvas;
        float sDash = 6.0f * pxToCanvas;
        float sGap = 4.0f * pxToCanvas;

        for (float sx : st.snapX) {
            DrawDashedLineGPU(QPointF(sx, visMinY), QPointF(sx, visMaxY), sThick, sDash, sGap, st.selectRed, 0.9f);
        }
        for (float sy : st.snapY) {
            DrawDashedLineGPU(QPointF(visMinX, sy), QPointF(visMaxX, sy), sThick, sDash, sGap, st.selectRed, 0.9f);
        }
    }

    gs_matrix_pop();
    gs_blend_state_pop();
}

void InteractiveViewport::SetZoom(float zoom) {
    zoom_ = std::clamp(zoom, 0.05f, 10.0f);
    emit ZoomChanged(zoom_);
    SyncRenderState();
}

void InteractiveViewport::ZoomFit() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas || canvas->width == 0 || canvas->height == 0) return;

    float padding = 32.0f;
    float availW = std::max(50.0f, static_cast<float>(width()) - padding * 2.0f);
    float availH = std::max(50.0f, static_cast<float>(height()) - padding * 2.0f);

    float scaleX = availW / static_cast<float>(canvas->width);
    float scaleY = availH / static_cast<float>(canvas->height);
    zoom_ = std::clamp(std::min(scaleX, scaleY), 0.05f, 10.0f);

    float drawnW = static_cast<float>(canvas->width) * zoom_;
    float drawnH = static_cast<float>(canvas->height) * zoom_;
    pan_offset_ = QPointF((width() - drawnW) * 0.5f, (height() - drawnH) * 0.5f);

    emit ZoomChanged(zoom_);
    SyncRenderState();
}

void InteractiveViewport::SetPresetScale(const QString& preset) {
    if (preset == "fit") {
        ZoomFit();
        return;
    }

    float targetZoom = 1.0f;
    if (preset == "50%") targetZoom = 0.5f;
    else if (preset == "100%") targetZoom = 1.0f;
    else if (preset == "200%") targetZoom = 2.0f;

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (canvas) {
        float drawnW = static_cast<float>(canvas->width) * targetZoom;
        float drawnH = static_cast<float>(canvas->height) * targetZoom;
        pan_offset_ = QPointF((width() - drawnW) * 0.5f, (height() - drawnH) * 0.5f);
    }
    SetZoom(targetZoom);
}

void InteractiveViewport::SetHandToolActive(bool active) {
    is_hand_tool_mode_ = active;
    setCursor(active ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

QPointF InteractiveViewport::CanvasToWidget(const QPointF& pt) const {
    return QPointF(pt.x() * zoom_ + pan_offset_.x(), pt.y() * zoom_ + pan_offset_.y());
}

QPointF InteractiveViewport::WidgetToCanvas(const QPointF& pt) const {
    return QPointF((pt.x() - pan_offset_.x()) / zoom_, (pt.y() - pan_offset_.y()) / zoom_);
}

InteractiveViewport::HandleType InteractiveViewport::HitTestHandles(
    const QRectF& rect, const QPointF& canvasPos, float handleSize, bool allowRotate) const
{
    float hs = handleSize / std::max(0.1f, zoom_);
    if (allowRotate) {
        QPointF rotCenter(rect.center().x(), rect.top() - kRotateStalkPx / std::max(0.1f, zoom_));
        float r = (handleSize * 0.7f) / std::max(0.1f, zoom_);
        double dx = canvasPos.x() - rotCenter.x();
        double dy = canvasPos.y() - rotCenter.y();
        if (dx * dx + dy * dy <= r * r) {
            return HandleType::Rotate;
        }
    }

    auto inHandle = [&](double x, double y) {
        return QRectF(x - hs * 0.5, y - hs * 0.5, hs, hs).contains(canvasPos);
    };

    if (inHandle(rect.left(), rect.top())) return HandleType::TL;
    if (inHandle(rect.center().x(), rect.top())) return HandleType::T;
    if (inHandle(rect.right(), rect.top())) return HandleType::TR;
    if (inHandle(rect.right(), rect.center().y())) return HandleType::R;
    if (inHandle(rect.right(), rect.bottom())) return HandleType::BR;
    if (inHandle(rect.center().x(), rect.bottom())) return HandleType::B;
    if (inHandle(rect.left(), rect.bottom())) return HandleType::BL;
    if (inHandle(rect.left(), rect.center().y())) return HandleType::L;

    return HandleType::None;
}

InteractiveViewport::HandleType InteractiveViewport::HitTestInputHandles(
    const InputTransform& t, const QPointF& canvasPos, float handleSize, bool allowRotate) const
{
    QPointF local = CanvasToLocalInput(t, canvasPos);
    QRectF localRect(-t.width * 0.5f, -t.height * 0.5f, t.width, t.height);
    return HitTestHandles(localRect, local, handleSize, allowRotate);
}

int InteractiveViewport::HitTestCorners(const Point2D corners[4], const QPointF& canvasPos, float handleRadius) const {
    float r = handleRadius / std::max(0.1f, zoom_);
    float r2 = r * r;

    for (int i = 0; i < 4; ++i) {
        float dx = corners[i].x - static_cast<float>(canvasPos.x());
        float dy = corners[i].y - static_cast<float>(canvasPos.y());
        if (dx * dx + dy * dy <= r2) {
            return i;
        }
    }
    return -1;
}

int InteractiveViewport::HitTestGridPoints(
    const std::vector<Point2D>& pts, int subdivision, const QPointF& canvasPos, float handleRadius) const
{
    float r = handleRadius / std::max(0.1f, zoom_);
    float r2 = r * r;
    for (int i = 0; i < static_cast<int>(pts.size()); ++i) {
        if (IsGridCornerIndex(i, subdivision)) continue;
        float dx = pts[i].x - static_cast<float>(canvasPos.x());
        float dy = pts[i].y - static_cast<float>(canvasPos.y());
        if (dx * dx + dy * dy <= r2) {
            return i;
        }
    }
    return -1;
}

void InteractiveViewport::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        is_space_down_ = true;
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_Escape && drag_mode_ != DragMode::None) {
        drag_mode_ = DragMode::None;
        active_handle_ = HandleType::None;
        active_pin_index_ = -1;
        active_grid_index_ = -1;
        active_snap_x_.clear();
        active_snap_y_.clear();
        setCursor((is_space_down_ || is_hand_tool_mode_) ? Qt::OpenHandCursor : Qt::ArrowCursor);
        SyncRenderState();
        event->accept();
        return;
    }

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    auto* selSrc = DisplayModel::Instance().GetSelectedSource();
    bool ctrl = (event->modifiers() & Qt::ControlModifier);

    if (ctrl && event->key() == Qt::Key_Z) {
        if (event->modifiers() & Qt::ShiftModifier) DisplayModel::Instance().Redo();
        else DisplayModel::Instance().Undo();
        event->accept();
        return;
    }
    if (ctrl && event->key() == Qt::Key_Y) {
        DisplayModel::Instance().Redo();
        event->accept();
        return;
    }

    if (canvas) {
        if (ctrl && event->key() == Qt::Key_V && DisplayModel::Instance().HasCopiedSource()) {
            DisplayModel::Instance().PasteSource(canvas->id);
            event->accept();
            return;
        }
        if (selSrc) {
            if (ctrl && event->key() == Qt::Key_C) {
                DisplayModel::Instance().CopySource(canvas->id, selSrc->id);
                event->accept();
                return;
            }
            if (ctrl && event->key() == Qt::Key_D) {
                DisplayModel::Instance().DuplicateSource(canvas->id, selSrc->id);
                event->accept();
                return;
            }
            if (!selSrc->locked) {
                if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
                    DisplayModel::Instance().RemoveSource(canvas->id, selSrc->id);
                    event->accept();
                    return;
                }
                if (ctrl && event->key() == Qt::Key_R) {
                    DisplayModel::Instance().ResetSourceTransform(canvas->id, selSrc->id);
                    event->accept();
                    return;
                }
                if (ctrl && event->key() == Qt::Key_F) {
                    DisplayModel::Instance().FitSourceToCanvas(canvas->id, selSrc->id, false);
                    event->accept();
                    return;
                }
                if (ctrl && event->key() == Qt::Key_E) {
                    DisplayModel::Instance().CenterSourceInCanvas(canvas->id, selSrc->id);
                    event->accept();
                    return;
                }

                float step = (event->modifiers() & Qt::ShiftModifier) ? 10.0f : 1.0f;
                float ndx = 0.0f, ndy = 0.0f;
                if (event->key() == Qt::Key_Left) ndx = -step;
                else if (event->key() == Qt::Key_Right) ndx = step;
                else if (event->key() == Qt::Key_Up) ndy = -step;
                else if (event->key() == Qt::Key_Down) ndy = step;

                if (ndx != 0.0f || ndy != 0.0f) {
                    if (DisplayModel::Instance().GetActiveTab() == CanvasViewTab::Input) {
                        InputTransform t = selSrc->input;
                        t.x += ndx;
                        t.y += ndy;
                        DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, t);
                    } else if (IsFrameType(selSrc->type)) {
                        OutputTransform ot = selSrc->output;
                        for (int i = 0; i < 4; ++i) {
                            ot.corners[i].x += ndx;
                            ot.corners[i].y += ndy;
                        }
                        for (auto& gp : ot.grid_points) {
                            gp.x += ndx;
                            gp.y += ndy;
                        }
                        ot.UpdateDerivedTransform();
                        DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, ot);
                    }
                    event->accept();
                    return;
                }
            }
        }
    }

    QWidget::keyPressEvent(event);
}

void InteractiveViewport::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        is_space_down_ = false;
        if (drag_mode_ != DragMode::Pan) {
            setCursor(is_hand_tool_mode_ ? Qt::OpenHandCursor : Qt::ArrowCursor);
        }
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void InteractiveViewport::mousePressEvent(QMouseEvent* event) {
    drag_start_widget_ = event->position();
    drag_start_canvas_ = WidgetToCanvas(drag_start_widget_);
    active_snap_x_.clear();
    active_snap_y_.clear();
    drag_undo_pushed_ = false;

    if (is_space_down_ || is_hand_tool_mode_ || event->button() == Qt::MiddleButton) {
        drag_mode_ = DragMode::Pan;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }

    if (event->button() != Qt::LeftButton) return;

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();
    auto* selSrc = DisplayModel::Instance().GetSelectedSource();

    if (activeTab == CanvasViewTab::Input) {
        if (selSrc && selSrc->visible && !selSrc->locked) {
            bool allowRotate = !IsFrameType(selSrc->type);
            HandleType ht = allowRotate
                ? HitTestInputHandles(selSrc->input, drag_start_canvas_, 12.0f, true)
                : HitTestHandles(QRectF(selSrc->input.x, selSrc->input.y, selSrc->input.width, selSrc->input.height),
                                 drag_start_canvas_, 12.0f, false);
            if (ht != HandleType::None) {
                drag_mode_ = DragMode::ResizeHandle;
                active_handle_ = ht;
                orig_input_ = selSrc->input;
                if (ht == HandleType::Rotate) {
                    drag_rotate_center_ = QPointF(orig_input_.x + orig_input_.width * 0.5f,
                                                  orig_input_.y + orig_input_.height * 0.5f);
                    drag_start_angle_ = static_cast<float>(std::atan2(
                        drag_start_canvas_.y() - drag_rotate_center_.y(),
                        drag_start_canvas_.x() - drag_rotate_center_.x()) * kRadToDeg);
                }
                return;
            }
        }

        auto frames = canvas->GetFrames();
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            auto* f = *it;
            if (!f || !f->visible) continue;
            QRectF r(f->input.x, f->input.y, f->input.width, f->input.height);
            if (r.contains(drag_start_canvas_)) {
                DisplayModel::Instance().SelectSource(f->id);
                if (!f->locked) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_input_ = f->input;
                }
                return;
            }
        }

        auto inputs = canvas->GetInputSources();
        for (auto it = inputs.rbegin(); it != inputs.rend(); ++it) {
            auto* in = *it;
            if (!in || !in->visible) continue;
            QPointF local = CanvasToLocalInput(in->input, drag_start_canvas_);
            QRectF localRect(-in->input.width * 0.5f, -in->input.height * 0.5f,
                             in->input.width, in->input.height);
            if (localRect.contains(local)) {
                DisplayModel::Instance().SelectSource(in->id);
                if (!in->locked) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_input_ = in->input;
                }
                return;
            }
        }
    } else {
        if (selSrc && IsFrameType(selSrc->type) && selSrc->visible && !selSrc->locked) {
            OutputEditMode mode = DisplayModel::Instance().GetEditMode();
            QPolygonF poly;
            for (int i = 0; i < 4; ++i) {
                poly << QPointF(selSrc->output.corners[i].x, selSrc->output.corners[i].y);
            }

            if (mode == OutputEditMode::EditPoint) {
                int pinIdx = HitTestCorners(selSrc->output.corners, drag_start_canvas_, 14.0f);
                if (pinIdx >= 0) {
                    drag_mode_ = DragMode::MoveCornerPin;
                    active_pin_index_ = pinIdx;
                    orig_output_ = selSrc->output;
                    return;
                }
                if (selSrc->output.subdivision > 1) {
                    int gIdx = HitTestGridPoints(selSrc->output.grid_points, selSrc->output.subdivision, drag_start_canvas_, 11.0f);
                    if (gIdx >= 0) {
                        drag_mode_ = DragMode::MoveGridPoint;
                        active_grid_index_ = gIdx;
                        orig_output_ = selSrc->output;
                        return;
                    }
                }
                if (poly.containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_output_ = selSrc->output;
                    return;
                }
            } else {
                QRectF bbox = poly.boundingRect();
                HandleType ht = HitTestHandles(bbox, drag_start_canvas_, 12.0f, true);
                if (ht != HandleType::None) {
                    drag_mode_ = DragMode::ResizeHandle;
                    active_handle_ = ht;
                    orig_output_ = selSrc->output;
                    if (ht == HandleType::Rotate) {
                        drag_rotate_center_ = bbox.center();
                        drag_start_angle_ = static_cast<float>(std::atan2(
                            drag_start_canvas_.y() - drag_rotate_center_.y(),
                            drag_start_canvas_.x() - drag_rotate_center_.x()) * kRadToDeg);
                    }
                    return;
                }
                if (poly.containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_output_ = selSrc->output;
                    return;
                }
            }
        }

        auto frames = canvas->GetFrames();
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            auto* f = *it;
            if (!f || !f->visible) continue;
            QPolygonF poly;
            for (int i = 0; i < 4; ++i) poly << QPointF(f->output.corners[i].x, f->output.corners[i].y);
            if (poly.containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                DisplayModel::Instance().SelectSource(f->id);
                if (!f->locked) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_output_ = f->output;
                }
                return;
            }
        }
    }
}

void InteractiveViewport::mouseMoveEvent(QMouseEvent* event) {
    QPointF currentWidget = event->position();
    QPointF currentCanvas = WidgetToCanvas(currentWidget);

    if (drag_mode_ == DragMode::Pan) {
        pan_offset_ += (currentWidget - drag_start_widget_);
        drag_start_widget_ = currentWidget;
        SyncRenderState();
        return;
    }

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    auto* selSrc = DisplayModel::Instance().GetSelectedSource();
    if (!canvas || !selSrc) return;

    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();

    if (drag_mode_ == DragMode::None) {
        if (is_space_down_ || is_hand_tool_mode_) {
            setCursor(Qt::OpenHandCursor);
        } else if (selSrc->visible && !selSrc->locked) {
            bool handleHovered = false;
            auto applyCursorForHandle = [&](HandleType ht) {
                if (ht == HandleType::Rotate) { setCursor(Qt::PointingHandCursor); handleHovered = true; }
                else if (ht == HandleType::TL || ht == HandleType::BR) { setCursor(Qt::SizeFDiagCursor); handleHovered = true; }
                else if (ht == HandleType::TR || ht == HandleType::BL) { setCursor(Qt::SizeBDiagCursor); handleHovered = true; }
                else if (ht == HandleType::L || ht == HandleType::R) { setCursor(Qt::SizeHorCursor); handleHovered = true; }
                else if (ht == HandleType::T || ht == HandleType::B) { setCursor(Qt::SizeVerCursor); handleHovered = true; }
            };

            if (activeTab == CanvasViewTab::Input) {
                bool allowRotate = !IsFrameType(selSrc->type);
                HandleType ht = allowRotate
                    ? HitTestInputHandles(selSrc->input, currentCanvas, 12.0f, true)
                    : HitTestHandles(QRectF(selSrc->input.x, selSrc->input.y, selSrc->input.width, selSrc->input.height),
                                     currentCanvas, 12.0f, false);
                applyCursorForHandle(ht);
            } else if (IsFrameType(selSrc->type)) {
                OutputEditMode mode = DisplayModel::Instance().GetEditMode();
                if (mode == OutputEditMode::Transform) {
                    QPolygonF poly;
                    for (int i = 0; i < 4; ++i) poly << QPointF(selSrc->output.corners[i].x, selSrc->output.corners[i].y);
                    applyCursorForHandle(HitTestHandles(poly.boundingRect(), currentCanvas, 12.0f, true));
                } else {
                    int pinIdx = HitTestCorners(selSrc->output.corners, currentCanvas, 14.0f);
                    if (pinIdx >= 0) {
                        setCursor(Qt::CrossCursor);
                        handleHovered = true;
                    } else if (selSrc->output.subdivision > 1 &&
                               HitTestGridPoints(selSrc->output.grid_points, selSrc->output.subdivision, currentCanvas, 11.0f) >= 0) {
                        setCursor(Qt::CrossCursor);
                        handleHovered = true;
                    }
                }
            }
            if (!handleHovered) {
                setCursor(Qt::ArrowCursor);
            }
        } else {
            setCursor(Qt::ArrowCursor);
        }
        return;
    }

    if (selSrc->locked) return;

    if (!drag_undo_pushed_) {
        std::string undoLabel = "Edit Transform";
        if (drag_mode_ == DragMode::MoveSource) undoLabel = "Move Source";
        else if (drag_mode_ == DragMode::MoveCornerPin) undoLabel = "Move Corner Pin";
        else if (drag_mode_ == DragMode::MoveGridPoint) undoLabel = "Move Mesh Point";
        else if (active_handle_ == HandleType::Rotate) undoLabel = "Rotate Source";
        else if (event->modifiers() & Qt::AltModifier) undoLabel = "Crop Source";
        DisplayModel::Instance().PushUndoState(undoLabel);
        drag_undo_pushed_ = true;
    }

    active_snap_x_.clear();
    active_snap_y_.clear();

    bool snapActive = DisplayModel::Instance().IsSnappingEnabled() &&
                      !(event->modifiers() & Qt::ControlModifier);
    float snapThresh = std::clamp(
        DisplayModel::Instance().GetConfig().snap_distance / std::max(0.2f, zoom_),
        4.0f, 40.0f);
    SnapTargets snapTargets = snapActive ? CollectSnapTargets(canvas, activeTab, selSrc->id) : SnapTargets{};

    QPointF delta = currentCanvas - drag_start_canvas_;

    if (drag_mode_ == DragMode::MoveSource) {
        if (activeTab == CanvasViewTab::Input) {
            float newX = orig_input_.x + static_cast<float>(delta.x());
            float newY = orig_input_.y + static_cast<float>(delta.y());

            if (snapActive) {
                float dxSnap = 0.0f, dySnap = 0.0f, lineX = 0.0f, lineY = 0.0f;
                if (FindBestSnapDelta({newX, newX + orig_input_.width * 0.5f, newX + orig_input_.width},
                                      snapTargets.x, snapThresh, dxSnap, lineX)) {
                    newX += dxSnap;
                    active_snap_x_.push_back(lineX);
                }
                if (FindBestSnapDelta({newY, newY + orig_input_.height * 0.5f, newY + orig_input_.height},
                                      snapTargets.y, snapThresh, dySnap, lineY)) {
                    newY += dySnap;
                    active_snap_y_.push_back(lineY);
                }
            }

            InputTransform updated = orig_input_;
            updated.x = newX;
            updated.y = newY;
            DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, updated);
        } else {
            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());

            if (snapActive) {
                float minX = orig_output_.corners[0].x, maxX = minX;
                float minY = orig_output_.corners[0].y, maxY = minY;
                std::vector<float> ax, ay;
                for (int i = 0; i < 4; ++i) {
                    float cx = orig_output_.corners[i].x + dx;
                    float cy = orig_output_.corners[i].y + dy;
                    ax.push_back(cx);
                    ay.push_back(cy);
                    minX = std::min(minX, cx); maxX = std::max(maxX, cx);
                    minY = std::min(minY, cy); maxY = std::max(maxY, cy);
                }
                ax.push_back((minX + maxX) * 0.5f);
                ay.push_back((minY + maxY) * 0.5f);

                float dxSnap = 0.0f, dySnap = 0.0f, lineX = 0.0f, lineY = 0.0f;
                if (FindBestSnapDelta(ax, snapTargets.x, snapThresh, dxSnap, lineX)) {
                    dx += dxSnap;
                    active_snap_x_.push_back(lineX);
                }
                if (FindBestSnapDelta(ay, snapTargets.y, snapThresh, dySnap, lineY)) {
                    dy += dySnap;
                    active_snap_y_.push_back(lineY);
                }
            }

            OutputTransform updated = orig_output_;
            for (int i = 0; i < 4; ++i) {
                updated.corners[i].x = orig_output_.corners[i].x + dx;
                updated.corners[i].y = orig_output_.corners[i].y + dy;
            }
            for (size_t i = 0; i < updated.grid_points.size() && i < orig_output_.grid_points.size(); ++i) {
                updated.grid_points[i].x = orig_output_.grid_points[i].x + dx;
                updated.grid_points[i].y = orig_output_.grid_points[i].y + dy;
            }
            updated.UpdateDerivedTransform();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
        }
        SyncRenderState();
    } else if (drag_mode_ == DragMode::ResizeHandle) {
        bool shiftDown = (event->modifiers() & Qt::ShiftModifier);
        bool altDown = (event->modifiers() & Qt::AltModifier);

        if (activeTab == CanvasViewTab::Input) {
            if (active_handle_ == HandleType::Rotate) {
                float curAngle = static_cast<float>(std::atan2(
                    currentCanvas.y() - drag_rotate_center_.y(),
                    currentCanvas.x() - drag_rotate_center_.x()) * kRadToDeg);
                float newRot = orig_input_.rotation + (curAngle - drag_start_angle_);
                if (shiftDown) {
                    newRot = std::round(newRot / 15.0f) * 15.0f;
                }
                InputTransform updated = orig_input_;
                updated.rotation = newRot;
                DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, updated);
                SyncRenderState();
                return;
            }

            QPointF ld = RotateVec(delta, -orig_input_.rotation);
            bool hasL = (active_handle_ == HandleType::L || active_handle_ == HandleType::TL || active_handle_ == HandleType::BL);
            bool hasR = (active_handle_ == HandleType::R || active_handle_ == HandleType::TR || active_handle_ == HandleType::BR);
            bool hasT = (active_handle_ == HandleType::T || active_handle_ == HandleType::TL || active_handle_ == HandleType::TR);
            bool hasB = (active_handle_ == HandleType::B || active_handle_ == HandleType::BL || active_handle_ == HandleType::BR);

            float dLeft = hasL ? static_cast<float>(ld.x()) : 0.0f;
            float dRight = hasR ? static_cast<float>(ld.x()) : 0.0f;
            float dTop = hasT ? static_cast<float>(ld.y()) : 0.0f;
            float dBottom = hasB ? static_cast<float>(ld.y()) : 0.0f;

            if (snapActive && std::fabs(orig_input_.rotation) < 0.01f) {
                float lineX = 0.0f, lineY = 0.0f, ds = 0.0f;
                if (hasL && FindBestSnapDelta({orig_input_.x + dLeft}, snapTargets.x, snapThresh, ds, lineX)) {
                    dLeft += ds;
                    active_snap_x_.push_back(lineX);
                } else if (hasR && FindBestSnapDelta({orig_input_.x + orig_input_.width + dRight}, snapTargets.x, snapThresh, ds, lineX)) {
                    dRight += ds;
                    active_snap_x_.push_back(lineX);
                }
                if (hasT && FindBestSnapDelta({orig_input_.y + dTop}, snapTargets.y, snapThresh, ds, lineY)) {
                    dTop += ds;
                    active_snap_y_.push_back(lineY);
                } else if (hasB && FindBestSnapDelta({orig_input_.y + orig_input_.height + dBottom}, snapTargets.y, snapThresh, ds, lineY)) {
                    dBottom += ds;
                    active_snap_y_.push_back(lineY);
                }
            }

            InputTransform updated = orig_input_;
            float origW = std::max(1.0f, orig_input_.width);
            float origH = std::max(1.0f, orig_input_.height);

            if (altDown && !IsFrameType(selSrc->type)) {
                float nativeW = 1920.0f, nativeH = 1080.0f;
                GetSourceNativeSize(*selSrc, *canvas, nativeW, nativeH);
                float cropL, cropT, cropR, cropB, origCroppedW, origCroppedH;
                ComputeClampedCrop(orig_input_, nativeW, nativeH, cropL, cropT, cropR, cropB, origCroppedW, origCroppedH);

                float pxPerCanvasX = origCroppedW / origW;
                float pxPerCanvasY = origCroppedH / origH;
                float& targetCropL = orig_input_.flip_h ? cropR : cropL;
                float& targetCropR = orig_input_.flip_h ? cropL : cropR;
                float& targetCropT = orig_input_.flip_v ? cropB : cropT;
                float& targetCropB = orig_input_.flip_v ? cropT : cropB;

                if (hasL) {
                    float dNat = std::clamp(dLeft * pxPerCanvasX, -targetCropL, origCroppedW - 8.0f);
                    targetCropL += dNat;
                    dLeft = dNat / pxPerCanvasX;
                }
                if (hasR) {
                    float dNat = std::clamp(-dRight * pxPerCanvasX, -targetCropR, origCroppedW - 8.0f);
                    targetCropR += dNat;
                    dRight = -dNat / pxPerCanvasX;
                }
                if (hasT) {
                    float dNat = std::clamp(dTop * pxPerCanvasY, -targetCropT, origCroppedH - 8.0f);
                    targetCropT += dNat;
                    dTop = dNat / pxPerCanvasY;
                }
                if (hasB) {
                    float dNat = std::clamp(-dBottom * pxPerCanvasY, -targetCropB, origCroppedH - 8.0f);
                    targetCropB += dNat;
                    dBottom = -dNat / pxPerCanvasY;
                }

                updated.crop_left = cropL;
                updated.crop_top = cropT;
                updated.crop_right = cropR;
                updated.crop_bottom = cropB;
            } else if (IsCornerHandle(static_cast<int>(active_handle_)) && !shiftDown) {
                float rawW = origW + dRight - dLeft;
                float rawH = origH + dBottom - dTop;
                float sx = rawW / origW;
                float sy = rawH / origH;
                float s = (std::fabs(sx - 1.0f) >= std::fabs(sy - 1.0f)) ? sx : sy;
                s = std::max(s, 10.0f / std::min(origW, origH));

                float newW = origW * s;
                float newH = origH * s;
                if (hasL) dLeft = origW - newW; else dRight = newW - origW;
                if (hasT) dTop = origH - newH; else dBottom = newH - origH;
            } else {
                if (hasL) dLeft = std::min(dLeft, origW - 10.0f);
                if (hasR) dRight = std::max(dRight, -(origW - 10.0f));
                if (hasT) dTop = std::min(dTop, origH - 10.0f);
                if (hasB) dBottom = std::max(dBottom, -(origH - 10.0f));
            }

            float finalW = std::max(4.0f, origW + dRight - dLeft);
            float finalH = std::max(4.0f, origH + dBottom - dTop);
            QPointF worldShift = RotateVec(QPointF((dLeft + dRight) * 0.5f, (dTop + dBottom) * 0.5f), orig_input_.rotation);
            float newCx = (orig_input_.x + origW * 0.5f) + static_cast<float>(worldShift.x());
            float newCy = (orig_input_.y + origH * 0.5f) + static_cast<float>(worldShift.y());

            updated.x = newCx - finalW * 0.5f;
            updated.y = newCy - finalH * 0.5f;
            updated.width = finalW;
            updated.height = finalH;

            DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, updated);
            SyncRenderState();
        } else {
            if (active_handle_ == HandleType::Rotate) {
                float curAngle = static_cast<float>(std::atan2(
                    currentCanvas.y() - drag_rotate_center_.y(),
                    currentCanvas.x() - drag_rotate_center_.x()) * kRadToDeg);
                float angleDelta = curAngle - drag_start_angle_;
                if (shiftDown) {
                    angleDelta = std::round(angleDelta / 15.0f) * 15.0f;
                }

                OutputTransform updated = orig_output_;
                for (int i = 0; i < 4; ++i) {
                    QPointF rel(orig_output_.corners[i].x - drag_rotate_center_.x(),
                                orig_output_.corners[i].y - drag_rotate_center_.y());
                    QPointF rot = RotateVec(rel, angleDelta);
                    updated.corners[i].x = static_cast<float>(drag_rotate_center_.x() + rot.x());
                    updated.corners[i].y = static_cast<float>(drag_rotate_center_.y() + rot.y());
                }
                for (size_t i = 0; i < updated.grid_points.size() && i < orig_output_.grid_points.size(); ++i) {
                    QPointF rel(orig_output_.grid_points[i].x - drag_rotate_center_.x(),
                                orig_output_.grid_points[i].y - drag_rotate_center_.y());
                    QPointF rot = RotateVec(rel, angleDelta);
                    updated.grid_points[i].x = static_cast<float>(drag_rotate_center_.x() + rot.x());
                    updated.grid_points[i].y = static_cast<float>(drag_rotate_center_.y() + rot.y());
                }
                updated.rotation = orig_output_.rotation + angleDelta;
                updated.UpdateDerivedTransform();
                DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
                SyncRenderState();
                return;
            }

            float minX = orig_output_.corners[0].x, maxX = minX;
            float minY = orig_output_.corners[0].y, maxY = minY;
            for (int i = 1; i < 4; ++i) {
                minX = std::min(minX, orig_output_.corners[i].x);
                maxX = std::max(maxX, orig_output_.corners[i].x);
                minY = std::min(minY, orig_output_.corners[i].y);
                maxY = std::max(maxY, orig_output_.corners[i].y);
            }
            float origW = std::max(1.0f, maxX - minX);
            float origH = std::max(1.0f, maxY - minY);

            bool hasL = (active_handle_ == HandleType::L || active_handle_ == HandleType::TL || active_handle_ == HandleType::BL);
            bool hasR = (active_handle_ == HandleType::R || active_handle_ == HandleType::TR || active_handle_ == HandleType::BR);
            bool hasT = (active_handle_ == HandleType::T || active_handle_ == HandleType::TL || active_handle_ == HandleType::TR);
            bool hasB = (active_handle_ == HandleType::B || active_handle_ == HandleType::BL || active_handle_ == HandleType::BR);

            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());

            if (snapActive) {
                float ds = 0.0f, line = 0.0f;
                if (hasL && FindBestSnapDelta({minX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                } else if (hasR && FindBestSnapDelta({maxX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                }
                if (hasT && FindBestSnapDelta({minY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                } else if (hasB && FindBestSnapDelta({maxY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                }
            }

            float anchorX = hasL ? maxX : minX;
            float anchorY = hasT ? maxY : minY;
            float newW = origW;
            float newH = origH;

            if (hasR) newW = std::max(10.0f, origW + dx);
            else if (hasL) newW = std::max(10.0f, origW - dx);

            if (hasB) newH = std::max(10.0f, origH + dy);
            else if (hasT) newH = std::max(10.0f, origH - dy);

            if (IsCornerHandle(static_cast<int>(active_handle_)) && !shiftDown) {
                float sx = newW / origW;
                float sy = newH / origH;
                float s = (std::fabs(sx - 1.0f) >= std::fabs(sy - 1.0f)) ? sx : sy;
                s = std::max(s, 10.0f / std::min(origW, origH));
                newW = origW * s;
                newH = origH * s;
            }

            float scaleX = newW / origW;
            float scaleY = newH / origH;

            OutputTransform updated = orig_output_;
            for (int i = 0; i < 4; ++i) {
                updated.corners[i].x = anchorX + (orig_output_.corners[i].x - anchorX) * scaleX;
                updated.corners[i].y = anchorY + (orig_output_.corners[i].y - anchorY) * scaleY;
            }
            for (size_t i = 0; i < updated.grid_points.size() && i < orig_output_.grid_points.size(); ++i) {
                updated.grid_points[i].x = anchorX + (orig_output_.grid_points[i].x - anchorX) * scaleX;
                updated.grid_points[i].y = anchorY + (orig_output_.grid_points[i].y - anchorY) * scaleY;
            }
            updated.UpdateDerivedTransform();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
            SyncRenderState();
        }
    } else if (drag_mode_ == DragMode::MoveCornerPin) {
        if (active_pin_index_ >= 0 && active_pin_index_ < 4) {
            float nx = orig_output_.corners[active_pin_index_].x + static_cast<float>(delta.x());
            float ny = orig_output_.corners[active_pin_index_].y + static_cast<float>(delta.y());

            if (snapActive) {
                float ds = 0.0f, line = 0.0f;
                if (FindBestSnapDelta({nx}, snapTargets.x, snapThresh, ds, line)) {
                    nx += ds;
                    active_snap_x_.push_back(line);
                }
                if (FindBestSnapDelta({ny}, snapTargets.y, snapThresh, ds, line)) {
                    ny += ds;
                    active_snap_y_.push_back(line);
                }
            }

            OutputTransform updated = orig_output_;
            updated.corners[active_pin_index_].x = nx;
            updated.corners[active_pin_index_].y = ny;
            updated.UpdateDerivedTransform();
            updated.RebuildGridPoints();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
            SyncRenderState();
        }
    } else if (drag_mode_ == DragMode::MoveGridPoint) {
        if (active_grid_index_ >= 0 && active_grid_index_ < static_cast<int>(orig_output_.grid_points.size())) {
            float nx = orig_output_.grid_points[active_grid_index_].x + static_cast<float>(delta.x());
            float ny = orig_output_.grid_points[active_grid_index_].y + static_cast<float>(delta.y());

            if (snapActive) {
                float ds = 0.0f, line = 0.0f;
                if (FindBestSnapDelta({nx}, snapTargets.x, snapThresh, ds, line)) {
                    nx += ds;
                    active_snap_x_.push_back(line);
                }
                if (FindBestSnapDelta({ny}, snapTargets.y, snapThresh, ds, line)) {
                    ny += ds;
                    active_snap_y_.push_back(line);
                }
            }

            OutputTransform updated = orig_output_;
            updated.grid_points[active_grid_index_].x = nx;
            updated.grid_points[active_grid_index_].y = ny;
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
            SyncRenderState();
        }
    }
}

void InteractiveViewport::mouseReleaseEvent(QMouseEvent*) {
    drag_mode_ = DragMode::None;
    active_handle_ = HandleType::None;
    active_pin_index_ = -1;
    active_grid_index_ = -1;
    drag_undo_pushed_ = false;
    active_snap_x_.clear();
    active_snap_y_.clear();
    setCursor((is_space_down_ || is_hand_tool_mode_) ? Qt::OpenHandCursor : Qt::ArrowCursor);
    SyncRenderState();
}

void InteractiveViewport::contextMenuEvent(QContextMenuEvent* event) {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    QPointF canvasPt = WidgetToCanvas(QPointF(event->pos()));
    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();

    if (activeTab == CanvasViewTab::Input) {
        bool selectedUnderCursor = false;
        auto frames = canvas->GetFrames();
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            auto* f = *it;
            if (!f || !f->visible) continue;
            if (QRectF(f->input.x, f->input.y, f->input.width, f->input.height).contains(canvasPt)) {
                DisplayModel::Instance().SelectSource(f->id);
                selectedUnderCursor = true;
                break;
            }
        }
        if (!selectedUnderCursor) {
            auto inputs = canvas->GetInputSources();
            for (auto it = inputs.rbegin(); it != inputs.rend(); ++it) {
                auto* in = *it;
                if (!in || !in->visible) continue;
                QPointF local = CanvasToLocalInput(in->input, canvasPt);
                if (QRectF(-in->input.width * 0.5f, -in->input.height * 0.5f, in->input.width, in->input.height).contains(local)) {
                    DisplayModel::Instance().SelectSource(in->id);
                    break;
                }
            }
        }
    } else {
        auto frames = canvas->GetFrames();
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            auto* f = *it;
            if (!f || !f->visible) continue;
            QPolygonF poly;
            for (int i = 0; i < 4; ++i) poly << QPointF(f->output.corners[i].x, f->output.corners[i].y);
            if (poly.containsPoint(canvasPt, Qt::OddEvenFill)) {
                DisplayModel::Instance().SelectSource(f->id);
                break;
            }
        }
    }

    auto* selSrc = DisplayModel::Instance().GetSelectedSource();
    QMenu menu(window() ? window() : this);

    if (selSrc) {
        std::string cid = canvas->id;
        std::string sid = selSrc->id;
        bool editable = !selSrc->locked;

        auto* transformMenu = menu.addMenu("Transform");
        QAction* actReset = transformMenu->addAction("Reset Transform (Ctrl+R)", [cid, sid]() {
            DisplayModel::Instance().ResetSourceTransform(cid, sid);
        });
        actReset->setEnabled(editable);

        QAction* actFit = transformMenu->addAction("Fit to Screen (Ctrl+F)", [cid, sid]() {
            DisplayModel::Instance().FitSourceToCanvas(cid, sid, false);
        });
        actFit->setEnabled(editable);

        QAction* actStretch = transformMenu->addAction("Stretch to Screen", [cid, sid]() {
            DisplayModel::Instance().FitSourceToCanvas(cid, sid, true);
        });
        actStretch->setEnabled(editable);

        QAction* actCenter = transformMenu->addAction("Center to Screen (Ctrl+E)", [cid, sid]() {
            DisplayModel::Instance().CenterSourceInCanvas(cid, sid);
        });
        actCenter->setEnabled(editable);

        transformMenu->addSeparator();
        QAction* actFlipH = transformMenu->addAction("Flip Horizontal", [cid, sid]() {
            auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
            if (!s || s->locked) return;
            DisplayModel::Instance().PushUndoState("Flip Horizontal");
            InputTransform t = s->input;
            t.flip_h = !t.flip_h;
            DisplayModel::Instance().UpdateSourceInput(cid, sid, t);
        });
        actFlipH->setCheckable(true);
        actFlipH->setChecked(selSrc->input.flip_h);
        actFlipH->setEnabled(editable);

        QAction* actFlipV = transformMenu->addAction("Flip Vertical", [cid, sid]() {
            auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
            if (!s || s->locked) return;
            DisplayModel::Instance().PushUndoState("Flip Vertical");
            InputTransform t = s->input;
            t.flip_v = !t.flip_v;
            DisplayModel::Instance().UpdateSourceInput(cid, sid, t);
        });
        actFlipV->setCheckable(true);
        actFlipV->setChecked(selSrc->input.flip_v);
        actFlipV->setEnabled(editable);

        if (activeTab == CanvasViewTab::Output && IsFrameType(selSrc->type)) {
            transformMenu->addSeparator();
            QAction* actResetPersp = transformMenu->addAction("Reset Perspective", [cid, sid]() {
                auto* c = DisplayModel::Instance().GetCanvasById(cid);
                auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
                if (!c || !s || s->locked) return;
                DisplayModel::Instance().PushUndoState("Reset Perspective");
                OutputTransform ot = s->output;
                ot.ResetCorners(static_cast<float>(c->width), static_cast<float>(c->height));
                DisplayModel::Instance().UpdateSourceOutput(cid, sid, ot);
            });
            actResetPersp->setEnabled(editable);
        }

        auto* orderMenu = menu.addMenu("Order");
        orderMenu->addAction("Move Up", [cid, sid]() { DisplayModel::Instance().MoveSource(cid, sid, -1); });
        orderMenu->addAction("Move Down", [cid, sid]() { DisplayModel::Instance().MoveSource(cid, sid, 1); });

        menu.addSeparator();
        menu.addAction("Duplicate (Ctrl+D)", [cid, sid]() { DisplayModel::Instance().DuplicateSource(cid, sid); });
        menu.addAction("Copy (Ctrl+C)", [cid, sid]() { DisplayModel::Instance().CopySource(cid, sid); });
        QAction* actPaste = menu.addAction("Paste (Ctrl+V)", [cid]() { DisplayModel::Instance().PasteSource(cid); });
        actPaste->setEnabled(DisplayModel::Instance().HasCopiedSource());

        menu.addSeparator();
        menu.addAction(selSrc->visible ? "Hide" : "Show", [cid, sid, vis = !selSrc->visible]() {
            DisplayModel::Instance().SetSourceVisible(cid, sid, vis);
        });
        menu.addAction(selSrc->locked ? "Unlock" : "Lock", [cid, sid, lck = !selSrc->locked]() {
            DisplayModel::Instance().SetSourceLocked(cid, sid, lck);
        });

        menu.addSeparator();
        QAction* actDel = menu.addAction("Remove (Del)", [cid, sid]() {
            DisplayModel::Instance().RemoveSource(cid, sid);
        });
        actDel->setEnabled(editable);
    } else {
        QAction* actPaste = menu.addAction("Paste (Ctrl+V)", [cid = canvas->id]() {
            DisplayModel::Instance().PasteSource(cid);
        });
        actPaste->setEnabled(DisplayModel::Instance().HasCopiedSource());
    }

    menu.addSeparator();
    menu.addAction("Scale to Window", this, &InteractiveViewport::ZoomFit);
    menu.exec(event->globalPos());
}

void InteractiveViewport::wheelEvent(QWheelEvent* event) {
    float numDegrees = event->angleDelta().y() / 8.0f;
    float numSteps = numDegrees / 15.0f;
    float factor = std::pow(1.15f, numSteps);

    QPointF mousePos = event->position();
    QPointF canvasPosBefore = WidgetToCanvas(mousePos);

    SetZoom(zoom_ * factor);

    QPointF canvasPosAfter = WidgetToCanvas(mousePos);
    pan_offset_ += (canvasPosAfter - canvasPosBefore) * zoom_;
    SyncRenderState();
}

} // namespace AeriaDisplay
