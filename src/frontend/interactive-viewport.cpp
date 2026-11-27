#include "interactive-viewport.hpp"
#include "core/display-model.hpp"
#include "render/video-feed-capture.hpp"
#include "style-constants.hpp"
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QMenu>
#include <obs.h>
#include <obs-frontend-api.h>
#include <cmath>
#include <algorithm>
#include <limits>

namespace AeriaDisplay {

namespace {
    constexpr float kDegToRad = 0.017453292519943295f;
    constexpr float kRadToDeg = 57.29577951308232f;
    constexpr float kRotateStalkPx = 22.0f;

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
        // Matches HandleType::TL(1), TR(3), BR(5), BL(7)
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

    QRectF ComputeSourceSubRect(const InputTransform& in, const QPixmap& pix, float nativeW, float nativeH) {
        float cropL, cropT, cropR, cropB, croppedW, croppedH;
        ComputeClampedCrop(in, nativeW, nativeH, cropL, cropT, cropR, cropB, croppedW, croppedH);
        return QRectF(
            (cropL / std::max(1.0f, nativeW)) * pix.width(),
            (cropT / std::max(1.0f, nativeH)) * pix.height(),
            (croppedW / std::max(1.0f, nativeW)) * pix.width(),
            (croppedH / std::max(1.0f, nativeH)) * pix.height()
        );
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

    void DrawObsSelectionBox(QPainter& p,
                             const QRectF& rect,
                             const InputTransform* cropInfo,
                             bool locked,
                             bool allowRotate) {
        float cropL = cropInfo ? (cropInfo->flip_h ? cropInfo->crop_right : cropInfo->crop_left) : 0.0f;
        float cropR = cropInfo ? (cropInfo->flip_h ? cropInfo->crop_left : cropInfo->crop_right) : 0.0f;
        float cropT = cropInfo ? (cropInfo->flip_v ? cropInfo->crop_bottom : cropInfo->crop_top) : 0.0f;
        float cropB = cropInfo ? (cropInfo->flip_v ? cropInfo->crop_top : cropInfo->crop_bottom) : 0.0f;

        QColor boxRed = locked ? QColor("#8F4043") : QColor("#FF0000");
        QColor cropGreen("#00E040");
        Qt::PenStyle baseStyle = locked ? Qt::DashLine : Qt::SolidLine;

        auto drawEdge = [&](const QPointF& a, const QPointF& b, bool cropped) {
            if (cropped && !locked) {
                p.setPen(QPen(cropGreen, 2.0f, Qt::DashLine));
            } else {
                p.setPen(QPen(boxRed, 1.5f, baseStyle));
            }
            p.drawLine(a, b);
        };

        drawEdge(rect.topLeft(), rect.topRight(), cropT > 0.5f);
        drawEdge(rect.topRight(), rect.bottomRight(), cropR > 0.5f);
        drawEdge(rect.bottomRight(), rect.bottomLeft(), cropB > 0.5f);
        drawEdge(rect.bottomLeft(), rect.topLeft(), cropL > 0.5f);

        if (locked) return;

        // 8 square OBS Red handles
        const float hs = 7.0f;
        p.setBrush(boxRed);
        p.setPen(QPen(QColor("#200000"), 1.0f));
        auto drawH = [&](double x, double y) {
            p.drawRect(QRectF(x - hs * 0.5, y - hs * 0.5, hs, hs));
        };

        drawH(rect.left(), rect.top());
        drawH(rect.center().x(), rect.top());
        drawH(rect.right(), rect.top());
        drawH(rect.right(), rect.center().y());
        drawH(rect.right(), rect.bottom());
        drawH(rect.center().x(), rect.bottom());
        drawH(rect.left(), rect.bottom());
        drawH(rect.left(), rect.center().y());

        if (allowRotate) {
            QPointF topMid(rect.center().x(), rect.top());
            QPointF rotCenter(rect.center().x(), rect.top() - kRotateStalkPx);
            p.setPen(QPen(boxRed, 1.5f));
            p.drawLine(topMid, rotCenter);
            p.setBrush(boxRed);
            p.setPen(QPen(QColor("#200000"), 1.0f));
            p.drawEllipse(rotCenter, 4.5, 4.5);
        }
    }

    QPixmap ComposeCanvasPreview(VirtualCanvas& canvas, int maxW, int maxH, int depth = 0);

    QPixmap CaptureCanvasSourcePreview(const CanvasSource& src, const std::string& ownerCanvasId,
                                       int targetW, int targetH, int depth = 0) {
        if (src.type == SourceType::ProgramOut) {
            return VideoFeedCapture::Instance().CaptureProgramOut(targetW, targetH);
        }
        if (src.type == SourceType::Scene || src.type == SourceType::ObsSource) {
            return VideoFeedCapture::Instance().CaptureSourceByName(src.target_name, targetW, targetH);
        }
        if (src.type == SourceType::Canvas && depth < 3 &&
            !src.target_name.empty() && src.target_name != ownerCanvasId) {
            VirtualCanvas subCanvas;
            if (DisplayModel::Instance().GetCanvasSnapshot(src.target_name, subCanvas)) {
                return ComposeCanvasPreview(subCanvas, std::clamp(targetW, 64, 960),
                                            std::clamp(targetH, 64, 540), depth + 1);
            }
        }
        return QPixmap();
    }

    QPixmap ComposeCanvasPreview(VirtualCanvas& canvas, int maxW, int maxH, int depth) {
        auto inputSources = canvas.GetInputSources();
        if (inputSources.empty()) {
            return QPixmap();
        }

        float cw = static_cast<float>(canvas.width > 0 ? canvas.width : 1920);
        float ch = static_cast<float>(canvas.height > 0 ? canvas.height : 1080);
        float fitScale = std::min(static_cast<float>(maxW) / cw, static_cast<float>(maxH) / ch);
        int compW = std::clamp(static_cast<int>(std::round(cw * fitScale)), 64, maxW);
        int compH = std::clamp(static_cast<int>(std::round(ch * fitScale)), 64, maxH);

        QPixmap compPix(compW, compH);
        compPix.fill(Qt::transparent);
        QPainter cp(&compPix);
        cp.setRenderHint(QPainter::SmoothPixmapTransform, true);
        float sx = static_cast<float>(compW) / cw;
        float sy = static_cast<float>(compH) / ch;

        for (auto* src : inputSources) {
            if (!src || !src->visible) continue;
            QRectF r(src->input.x * sx, src->input.y * sy, src->input.width * sx, src->input.height * sy);
            int sw = std::max(1, static_cast<int>(std::round(r.width())));
            int sh = std::max(1, static_cast<int>(std::round(r.height())));

            float nativeW = 1920.0f, nativeH = 1080.0f;
            GetSourceNativeSize(*src, canvas, nativeW, nativeH);
            float cropL, cropT, cropR, cropB, croppedW, croppedH;
            ComputeClampedCrop(src->input, nativeW, nativeH, cropL, cropT, cropR, cropB, croppedW, croppedH);

            int capW = std::clamp(static_cast<int>(std::round(sw * (nativeW / croppedW))), 64, 1920);
            int capH = std::clamp(static_cast<int>(std::round(sh * (nativeH / croppedH))), 64, 1080);
            QPixmap sp = CaptureCanvasSourcePreview(*src, canvas.id, capW, capH, depth);
            if (!sp.isNull()) {
                QRectF subRect = ComputeSourceSubRect(src->input, sp, nativeW, nativeH);
                cp.save();
                cp.translate(r.center());
                if (std::fabs(src->input.rotation) > 0.01f) cp.rotate(src->input.rotation);
                if (src->input.flip_h || src->input.flip_v) {
                    cp.scale(src->input.flip_h ? -1.0 : 1.0, src->input.flip_v ? -1.0 : 1.0);
                }
                cp.translate(-r.width() * 0.5, -r.height() * 0.5);
                cp.setOpacity(src->input.opacity);
                cp.drawPixmap(QRectF(0, 0, sw, sh), sp, subRect);
                cp.restore();
            }
        }
        cp.end();
        return compPix;
    }
}

InteractiveViewport::InteractiveViewport(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setStyleSheet("background: #1D2026;");

    // 30 FPS Live Preview Refresh Timer
    refresh_timer_ = new QTimer(this);
    connect(refresh_timer_, &QTimer::timeout, this, [this]() {
        if (isVisible()) {
            update();
        }
    });
    refresh_timer_->start(33);

    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, [this](const std::string&) {
        ZoomFit();
        update();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SourceTransformChanged, this, [this](const std::string&) {
        update();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SourceListChanged, this, [this]() {
        update();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::ConfigChanged, this, [this]() {
        update();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::TabChanged, this, [this](CanvasViewTab) {
        update();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::EditModeChanged, this, [this](OutputEditMode) {
        update();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, [this](const std::string&) {
        update();
    });
}

void InteractiveViewport::SetZoom(float zoom) {
    zoom_ = std::clamp(zoom, 0.05f, 10.0f);
    emit ZoomChanged(zoom_);
    update();
}

void InteractiveViewport::ZoomFit() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas || canvas->width == 0 || canvas->height == 0) return;

    float padding = 40.0f;
    float availW = std::max(100.0f, static_cast<float>(width()) - padding * 2.0f);
    float availH = std::max(100.0f, static_cast<float>(height()) - padding * 2.0f);

    float scaleX = availW / static_cast<float>(canvas->width);
    float scaleY = availH / static_cast<float>(canvas->height);
    zoom_ = std::min(scaleX, scaleY);
    if (zoom_ <= 0.0f) zoom_ = 0.5f;

    float canvasScreenW = canvas->width * zoom_;
    float canvasScreenH = canvas->height * zoom_;
    pan_offset_.setX((width() - canvasScreenW) * 0.5f);
    pan_offset_.setY((height() - canvasScreenH) * 0.5f);

    emit ZoomChanged(zoom_);
    update();
}

void InteractiveViewport::SetPresetScale(const QString& preset) {
    if (preset == "fit") {
        ZoomFit();
    } else if (preset == "50%") {
        SetZoom(0.5f);
    } else if (preset == "100%") {
        SetZoom(1.0f);
    } else if (preset == "200%") {
        SetZoom(2.0f);
    }
}

void InteractiveViewport::SetHandToolActive(bool active) {
    is_hand_tool_mode_ = active;
    if (is_hand_tool_mode_) {
        setCursor(Qt::OpenHandCursor);
    } else if (!is_space_down_) {
        setCursor(Qt::ArrowCursor);
    }
}

QPointF InteractiveViewport::CanvasToWidget(const QPointF& pt) const {
    return QPointF(pt.x() * zoom_ + pan_offset_.x(), pt.y() * zoom_ + pan_offset_.y());
}

QPointF InteractiveViewport::WidgetToCanvas(const QPointF& pt) const {
    if (std::fabs(zoom_) < 1e-6f) return pt;
    return QPointF((pt.x() - pan_offset_.x()) / zoom_, (pt.y() - pan_offset_.y()) / zoom_);
}

QRectF InteractiveViewport::CanvasToWidget(const QRectF& r) const {
    return QRectF(r.x() * zoom_ + pan_offset_.x(),
                  r.y() * zoom_ + pan_offset_.y(),
                  r.width() * zoom_,
                  r.height() * zoom_);
}

QRectF InteractiveViewport::WidgetToCanvas(const QRectF& r) const {
    if (std::fabs(zoom_) < 1e-6f) return r;
    return QRectF((r.x() - pan_offset_.x()) / zoom_,
                  (r.y() - pan_offset_.y()) / zoom_,
                  r.width() / zoom_,
                  r.height() / zoom_);
}

void InteractiveViewport::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (pan_offset_.isNull()) {
        ZoomFit();
    }
}

void InteractiveViewport::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    // Dark workspace background matching OBS Studio
    p.fillRect(rect(), QColor("#1D2026"));

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) {
        p.setPen(QColor("#7F8694"));
        p.setFont(QFont("Segoe UI", 11, QFont::Bold));
        p.drawText(rect(), Qt::AlignCenter, "No Virtual Canvas\nClick '+' under Virtual Canvas to create one");
        return;
    }

    // Outer canvas boundary rectangle: pure black preview with subtle neutral border (OBS-matched)
    QRectF canvasWidgetRect = CanvasToWidget(QRectF(0, 0, canvas->width, canvas->height));
    p.fillRect(canvasWidgetRect, QColor("#000000"));
    p.setPen(QPen(QColor("#3A3F4B"), 1.0f));
    p.setBrush(Qt::NoBrush);
    p.drawRect(canvasWidgetRect);

    if (canvas->sources.empty()) {
        return;
    }

    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();
    if (activeTab == CanvasViewTab::Input) {
        DrawInputCanvas(p, canvas, canvasWidgetRect);
    } else {
        DrawOutputCanvas(p, canvas, canvasWidgetRect);
    }

    DrawSnapLines(p);
}

void InteractiveViewport::DrawInputCanvas(QPainter& p, VirtualCanvas* canvas, const QRectF& /*canvasWidgetRect*/) {
    const std::string& selId = DisplayModel::Instance().GetSelectedSourceId();
    const CanvasSource* selectedInputSrc = nullptr;

    // 1. Draw Lower Zone (Input Sources with Live OBS Video Feed + Crop)
    auto inputSources = canvas->GetInputSources();
    for (auto* src : inputSources) {
        if (!src || !src->visible) continue;
        if (src->id == selId) selectedInputSrc = src;

        QRectF srcRect = CanvasToWidget(QRectF(src->input.x, src->input.y, src->input.width, src->input.height));
        int targetW = std::max(1, static_cast<int>(std::round(srcRect.width())));
        int targetH = std::max(1, static_cast<int>(std::round(srcRect.height())));

        float nativeW = 1920.0f, nativeH = 1080.0f;
        GetSourceNativeSize(*src, *canvas, nativeW, nativeH);
        float cropL, cropT, cropR, cropB, croppedW, croppedH;
        ComputeClampedCrop(src->input, nativeW, nativeH, cropL, cropT, cropR, cropB, croppedW, croppedH);

        int capW = std::clamp(static_cast<int>(std::round(targetW * (nativeW / croppedW))), 64, 1920);
        int capH = std::clamp(static_cast<int>(std::round(targetH * (nativeH / croppedH))), 64, 1080);
        QPixmap livePix = CaptureCanvasSourcePreview(*src, canvas->id, capW, capH);

        p.save();
        p.translate(srcRect.center());
        if (std::fabs(src->input.rotation) > 0.01f) {
            p.rotate(src->input.rotation);
        }
        if (src->input.flip_h || src->input.flip_v) {
            p.scale(src->input.flip_h ? -1.0 : 1.0, src->input.flip_v ? -1.0 : 1.0);
        }
        p.translate(-srcRect.width() * 0.5, -srcRect.height() * 0.5);
        p.setOpacity(src->input.opacity);

        if (!livePix.isNull()) {
            QRectF subRect = ComputeSourceSubRect(src->input, livePix, nativeW, nativeH);
            p.drawPixmap(QRectF(0, 0, srcRect.width(), srcRect.height()), livePix, subRect);
        } else {
            p.fillRect(QRectF(0, 0, srcRect.width(), srcRect.height()), QColor(24, 28, 36, 200));
            p.setPen(QColor("#7F8694"));
            p.setFont(QFont("Segoe UI", 9));
            p.drawText(QRectF(0, 0, srcRect.width(), srcRect.height()), Qt::AlignCenter,
                       QString::fromStdString(src->name));
        }
        p.restore();
    }

    // 2. Draw Upper Zone (Frames / Slices over the Input Sources)
    auto frames = canvas->GetFrames();
    for (auto* frame : frames) {
        if (!frame || !frame->visible) continue;

        QRectF frameRect = CanvasToWidget(QRectF(frame->input.x, frame->input.y, frame->input.width, frame->input.height));
        bool isSel = (frame->id == selId);

        p.fillRect(frameRect, isSel ? QColor(255, 255, 255, 16) : QColor(255, 255, 255, 8));
        if (!isSel) {
            p.setPen(QPen(QColor("#6D7688"), 1.2f));
            p.setBrush(Qt::NoBrush);
            p.drawRect(frameRect);
        }

        // Subtle center label pill
        p.setBrush(QColor(24, 27, 34, 210));
        p.setPen(QPen(isSel ? QColor("#FF0000") : QColor("#4D5466"), 1.0f));
        QRectF pillRect(frameRect.center().x() - 52, frameRect.center().y() - 13, 104, 26);
        p.drawRoundedRect(pillRect, 3, 3);

        p.setPen(QColor(isSel ? "#FFFFFF" : "#C8CDD6"));
        p.setFont(QFont("Segoe UI", 9, QFont::Bold));
        QString labelText = QString::fromStdString(frame->name);
        if (frame->locked) labelText += " *";
        p.drawText(pillRect, Qt::AlignCenter, labelText);

        if (isSel) {
            DrawObsSelectionBox(p, frameRect, nullptr, frame->locked, false);
        }
    }

    // 3. Draw Selected Input Source OBS Transform Box & Handles on Top (OBS Preview parity)
    if (selectedInputSrc) {
        QRectF srcRect = CanvasToWidget(QRectF(
            selectedInputSrc->input.x, selectedInputSrc->input.y,
            selectedInputSrc->input.width, selectedInputSrc->input.height));
        p.save();
        p.translate(srcRect.center());
        if (std::fabs(selectedInputSrc->input.rotation) > 0.01f) {
            p.rotate(selectedInputSrc->input.rotation);
        }
        QRectF localRect(-srcRect.width() * 0.5, -srcRect.height() * 0.5, srcRect.width(), srcRect.height());
        DrawObsSelectionBox(p, localRect, &selectedInputSrc->input, selectedInputSrc->locked, true);
        p.restore();
    }
}

void InteractiveViewport::DrawOutputCanvas(QPainter& p, VirtualCanvas* canvas, const QRectF& canvasWidgetRect) {
    const std::string& selId = DisplayModel::Instance().GetSelectedSourceId();
    OutputEditMode editMode = DisplayModel::Instance().GetEditMode();

    // Capture Composite Input Video Feed to slice from
    QPixmap inputPix = ComposeCanvasPreview(*canvas, 960, 540);

    auto frames = canvas->GetFrames();
    if (frames.empty()) {
        if (!inputPix.isNull()) {
            p.drawPixmap(canvasWidgetRect.toRect(), inputPix);
        }
        return;
    }

    for (auto* frame : frames) {
        if (!frame || !frame->visible) continue;

        bool isSel = (frame->id == selId);

        QPointF cWidget[4];
        for (int i = 0; i < 4; ++i) {
            cWidget[i] = CanvasToWidget(QPointF(frame->output.corners[i].x, frame->output.corners[i].y));
        }

        QPolygonF poly;
        poly << cWidget[0] << cWidget[1] << cWidget[2] << cWidget[3];

        // Crop the input slice preserving exact UV alignment
        if (!inputPix.isNull() && canvas->width > 0 && canvas->height > 0 &&
            frame->input.width > 0.0f && frame->input.height > 0.0f) {
            float scaleX = static_cast<float>(inputPix.width()) / static_cast<float>(canvas->width);
            float scaleY = static_cast<float>(inputPix.height()) / static_cast<float>(canvas->height);
            int fX = static_cast<int>(std::round(frame->input.x * scaleX));
            int fY = static_cast<int>(std::round(frame->input.y * scaleY));
            int fW = std::max(1, static_cast<int>(std::round(frame->input.width * scaleX)));
            int fH = std::max(1, static_cast<int>(std::round(frame->input.height * scaleY)));

            QRect frameBounds(fX, fY, fW, fH);
            QRect validCrop = frameBounds.intersected(inputPix.rect());

            if (validCrop.width() > 0 && validCrop.height() > 0) {
                QPixmap slicePix(fW, fH);
                slicePix.fill(Qt::transparent);
                {
                    QPainter sp(&slicePix);
                    sp.drawPixmap(validCrop.x() - fX, validCrop.y() - fY, inputPix,
                                  validCrop.x(), validCrop.y(), validCrop.width(), validCrop.height());
                }

                int sub = std::max(1, frame->output.subdivision);
                int count = sub + 1;
                if (sub > 1 && static_cast<int>(frame->output.grid_points.size()) == count * count) {
                    for (int r = 0; r < sub; ++r) {
                        double y0 = (r * slicePix.height()) / static_cast<double>(sub);
                        double y1 = ((r + 1) * slicePix.height()) / static_cast<double>(sub);
                        for (int c = 0; c < sub; ++c) {
                            double x0 = (c * slicePix.width()) / static_cast<double>(sub);
                            double x1 = ((c + 1) * slicePix.width()) / static_cast<double>(sub);
                            QRectF srcCellRect(x0, y0, std::max(1.0, x1 - x0), std::max(1.0, y1 - y0));

                            QPolygonF srcCellPoly;
                            srcCellPoly << QPointF(0, 0)
                                        << QPointF(srcCellRect.width(), 0)
                                        << QPointF(srcCellRect.width(), srcCellRect.height())
                                        << QPointF(0, srcCellRect.height());

                            QPolygonF dstCellPoly;
                            dstCellPoly << CanvasToWidget(QPointF(frame->output.grid_points[r * count + c].x, frame->output.grid_points[r * count + c].y))
                                        << CanvasToWidget(QPointF(frame->output.grid_points[r * count + c + 1].x, frame->output.grid_points[r * count + c + 1].y))
                                        << CanvasToWidget(QPointF(frame->output.grid_points[(r + 1) * count + c + 1].x, frame->output.grid_points[(r + 1) * count + c + 1].y))
                                        << CanvasToWidget(QPointF(frame->output.grid_points[(r + 1) * count + c].x, frame->output.grid_points[(r + 1) * count + c].y));

                            QTransform cellXform;
                            if (QTransform::quadToQuad(srcCellPoly, dstCellPoly, cellXform)) {
                                p.save();
                                QPainterPath clipPath;
                                clipPath.addPolygon(dstCellPoly);
                                p.setClipPath(clipPath);
                                p.setTransform(cellXform, true);
                                p.setOpacity(frame->input.opacity);
                                p.drawPixmap(QRectF(0, 0, srcCellRect.width(), srcCellRect.height()), slicePix, srcCellRect);
                                p.restore();
                            }
                        }
                    }
                } else {
                    QPolygonF srcPoly;
                    srcPoly << QPointF(0, 0)
                            << QPointF(slicePix.width(), 0)
                            << QPointF(slicePix.width(), slicePix.height())
                            << QPointF(0, slicePix.height());

                    QPolygonF dstPoly;
                    dstPoly << cWidget[0] << cWidget[1] << cWidget[2] << cWidget[3];

                    QTransform warpTransform;
                    if (QTransform::quadToQuad(srcPoly, dstPoly, warpTransform)) {
                        p.save();
                        QPainterPath clipPath;
                        clipPath.addPolygon(poly);
                        p.setClipPath(clipPath);
                        p.setTransform(warpTransform, true);
                        p.setOpacity(frame->input.opacity);
                        p.drawPixmap(0, 0, slicePix.width(), slicePix.height(), slicePix);
                        p.restore();
                    }
                }
            }
        }

        // Draw quad outline (neutral when unselected, OBS red/blue when selected)
        QColor quadOutline = isSel ? (frame->locked ? QColor("#8F4043") : QColor("#E5252A")) : QColor("#6D7688");
        p.setBrush(isSel ? QColor(255, 255, 255, 14) : QColor(255, 255, 255, 8));
        p.setPen(QPen(quadOutline, isSel ? 1.8f : 1.2f, frame->locked ? Qt::DashLine : Qt::SolidLine));
        p.drawPolygon(poly);

        // Center Pill Badge
        QPointF center = (cWidget[0] + cWidget[1] + cWidget[2] + cWidget[3]) * 0.25f;
        p.setBrush(QColor(24, 27, 34, 210));
        p.setPen(QPen(isSel ? quadOutline : QColor("#4D5466"), 1.0f));
        QRectF pillRect(center.x() - 52, center.y() - 13, 104, 26);
        p.drawRoundedRect(pillRect, 3, 3);

        p.setPen(QColor(isSel ? "#FFFFFF" : "#C8CDD6"));
        p.setFont(QFont("Segoe UI", 9, QFont::Bold));
        QString labelText = QString::fromStdString(frame->name);
        if (frame->locked) labelText += " *";
        p.drawText(pillRect, Qt::AlignCenter, labelText);

        // Interior subdivision mesh lines
        if (frame->output.subdivision > 1) {
            int sub = frame->output.subdivision;
            int count = sub + 1;
            p.setPen(QPen(QColor(230, 232, 236, 110), 1.0f, Qt::DashLine));

            if (static_cast<int>(frame->output.grid_points.size()) == count * count) {
                for (int r = 0; r < count; ++r) {
                    for (int c = 0; c < count - 1; ++c) {
                        QPointF p1 = CanvasToWidget(QPointF(frame->output.grid_points[r * count + c].x, frame->output.grid_points[r * count + c].y));
                        QPointF p2 = CanvasToWidget(QPointF(frame->output.grid_points[r * count + (c + 1)].x, frame->output.grid_points[r * count + (c + 1)].y));
                        p.drawLine(p1, p2);
                    }
                }
                for (int c = 0; c < count; ++c) {
                    for (int r = 0; r < count - 1; ++r) {
                        QPointF p1 = CanvasToWidget(QPointF(frame->output.grid_points[r * count + c].x, frame->output.grid_points[r * count + c].y));
                        QPointF p2 = CanvasToWidget(QPointF(frame->output.grid_points[(r + 1) * count + c].x, frame->output.grid_points[(r + 1) * count + c].y));
                        p.drawLine(p1, p2);
                    }
                }
            }
        }

        // Draw Handles if selected
        if (isSel) {
            if (editMode == OutputEditMode::EditPoint) {
                if (!frame->locked) {
                    // Draw interior / edge mesh control points when subdivision > 1
                    if (frame->output.subdivision > 1) {
                        int sub = frame->output.subdivision;
                        int total = static_cast<int>(frame->output.grid_points.size());
                        for (int idx = 0; idx < total; ++idx) {
                            if (IsGridCornerIndex(idx, sub)) continue;
                            QPointF gpt = CanvasToWidget(QPointF(frame->output.grid_points[idx].x, frame->output.grid_points[idx].y));
                            p.setBrush(QColor("#3A3F4B"));
                            p.setPen(QPen(QColor("#E6E8EC"), 1.2f));
                            p.drawEllipse(gpt, 4.5, 4.5);
                        }
                    }

                    // 4 Corner Control Handles (OBS Blue pins)
                    float radius = 7.0f;
                    for (int i = 0; i < 4; ++i) {
                        p.setBrush(QColor("#2B5CD6"));
                        p.setPen(QPen(QColor("#FFFFFF"), 1.5f));
                        p.drawEllipse(cWidget[i], radius, radius);

                        p.setPen(QColor("#FFFFFF"));
                        p.setFont(QFont("Segoe UI", 7, QFont::Bold));
                        p.drawText(QRectF(cWidget[i].x() - 10, cWidget[i].y() - 10, 20, 20), Qt::AlignCenter, QString::number(i + 1));
                    }
                }
            } else {
                // Transform Mode: OBS Red Bounding Box + 8 Handles + Top Rotate Stalk
                QRectF bbox = poly.boundingRect();
                DrawObsSelectionBox(p, bbox, nullptr, frame->locked, true);
            }
        }
    }
}

void InteractiveViewport::DrawSnapLines(QPainter& p) {
    if (!DisplayModel::Instance().IsSnappingEnabled()) return;

    p.setPen(QPen(QColor(255, 60, 60, 210), 1.0f, Qt::DashLine));
    for (float x : active_snap_x_) {
        float screenX = x * zoom_ + pan_offset_.x();
        p.drawLine(QPointF(screenX, 0), QPointF(screenX, height()));
    }
    for (float y : active_snap_y_) {
        float screenY = y * zoom_ + pan_offset_.y();
        p.drawLine(QPointF(0, screenY), QPointF(width(), screenY));
    }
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
        float dx = corners[i].x - canvasPos.x();
        float dy = corners[i].y - canvasPos.y();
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
        float dx = pts[i].x - canvasPos.x();
        float dy = pts[i].y - canvasPos.y();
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
        update();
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

    // Hand tool / Space + Left Click / Middle Click: PAN CANVAS (Alt is reserved for OBS Crop)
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

        // Hit test frames top-to-bottom (reverse draw order)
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

        // Hit test input sources top-to-bottom (reverse draw order, rotation-aware)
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
        // Canvas Output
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
                // Transform Mode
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

        // Select and optionally drag other frames top-to-bottom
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
        update();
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
        update();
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
                update();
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

            // Snap axis-aligned moving edges when unrotated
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
                // OBS-style Alt + Drag Crop (anchored on opposite edge, preserving scale)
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
                // Default OBS corner drag preserves aspect ratio; Shift unlocks stretch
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
                // Free stretch (Shift + corner, or edge handles T/B/L/R)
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
            update();
        } else {
            // Output Transform Mode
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
                update();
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
            update();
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
            update();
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
            update();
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
    update();
}

void InteractiveViewport::contextMenuEvent(QContextMenuEvent* event) {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    QPointF canvasPt = WidgetToCanvas(QPointF(event->pos()));
    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();

    // Auto-select item under right-click cursor if hit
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
    QMenu menu(this);
    menu.setStyleSheet(kMenuStylesheet);

    if (selSrc) {
        std::string cid = canvas->id;
        std::string sid = selSrc->id;
        bool editable = !selSrc->locked;

        auto* transformMenu = menu.addMenu("Transform");
        transformMenu->setStyleSheet(kMenuStylesheet);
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
        orderMenu->setStyleSheet(kMenuStylesheet);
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
    update();
}

} // namespace AeriaDisplay
