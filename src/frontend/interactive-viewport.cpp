#include "interactive-viewport.hpp"
#include "core/display-model.hpp"
#include "render/video-feed-capture.hpp"
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <cmath>
#include <algorithm>

namespace AeriaDisplay {

namespace {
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
            QPixmap sp = CaptureCanvasSourcePreview(*src, canvas.id, sw, sh, depth);
            if (!sp.isNull()) {
                cp.save();
                cp.translate(r.center());
                if (std::fabs(src->input.rotation) > 0.01f) cp.rotate(src->input.rotation);
                if (src->input.flip_h || src->input.flip_v) {
                    cp.scale(src->input.flip_h ? -1.0 : 1.0, src->input.flip_v ? -1.0 : 1.0);
                }
                cp.translate(-r.width() * 0.5, -r.height() * 0.5);
                cp.setOpacity(src->input.opacity);
                cp.drawPixmap(0, 0, sw, sh, sp);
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
    setStyleSheet("background: #101216;");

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

    // Dark workspace background
    p.fillRect(rect(), QColor("#101216"));

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) {
        p.setPen(QColor("#7C88A1"));
        p.setFont(QFont("Segoe UI", 12, QFont::Bold));
        p.drawText(rect(), Qt::AlignCenter, "No Virtual Canvas\nClick '+' under Virtual Canvas to create one");
        return;
    }

    // Outer canvas boundary rectangle
    QRectF canvasWidgetRect = CanvasToWidget(QRectF(0, 0, canvas->width, canvas->height));

    // Canvas background
    p.fillRect(canvasWidgetRect, QColor("#161A22"));
    p.setPen(QPen(QColor("#FF1744"), 1.5f)); // Distinct red canvas border
    p.drawRect(canvasWidgetRect);

    if (canvas->sources.empty()) {
        p.setPen(QColor("#7C88A1"));
        p.setFont(QFont("Segoe UI", 11));
        p.drawText(canvasWidgetRect, Qt::AlignCenter, "Canvas is Empty\nClick '+' under Canvas Sources to add PROGRAM OUT, SCENE, or FRAME");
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

    // 1. Draw Lower Zone (Input Sources with Live OBS Video Feed)
    auto inputSources = canvas->GetInputSources();
    for (auto* src : inputSources) {
        if (!src || !src->visible) continue;

        QRectF srcRect = CanvasToWidget(QRectF(src->input.x, src->input.y, src->input.width, src->input.height));
        bool isSel = (src->id == selId);

        // Capture live video feed
        int targetW = static_cast<int>(srcRect.width());
        int targetH = static_cast<int>(srcRect.height());
        if (targetW <= 0) targetW = static_cast<int>(src->input.width);
        if (targetH <= 0) targetH = static_cast<int>(src->input.height);

        QPixmap livePix = CaptureCanvasSourcePreview(*src, canvas->id, targetW, targetH);

        p.save();
        p.translate(srcRect.center());
        if (std::fabs(src->input.rotation) > 0.01f) {
            p.rotate(src->input.rotation);
        }
        if (src->input.flip_h || src->input.flip_v) {
            p.scale(src->input.flip_h ? -1.0 : 1.0, src->input.flip_v ? -1.0 : 1.0);
        }
        p.translate(-srcRect.width() * 0.5f, -srcRect.height() * 0.5f);
        p.setOpacity(src->input.opacity);

        if (!livePix.isNull()) {
            p.drawPixmap(0, 0, static_cast<int>(srcRect.width()), static_cast<int>(srcRect.height()), livePix);
        } else {
            // Fallback card if video not ready
            p.fillRect(QRectF(0, 0, srcRect.width(), srcRect.height()), QColor(30, 36, 48, 200));
        }

        // Selection Border
        p.setPen(QPen(isSel ? QColor("#00D2FF") : QColor("#363E52"), isSel ? 2.0f : 1.0f));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(0, 0, srcRect.width(), srcRect.height()));

        // Source Name Badge
        p.setBrush(QColor(20, 24, 32, 220));
        p.setPen(Qt::NoPen);
        QRectF badgeRect(4, 4, std::min(160.0, srcRect.width() - 8), 20);
        p.drawRoundedRect(badgeRect, 3, 3);
        p.setPen(QColor(isSel ? "#00D2FF" : "#E0E0E0"));
        p.setFont(QFont("Segoe UI", 8, isSel ? QFont::Bold : QFont::Normal));
        p.drawText(badgeRect, Qt::AlignCenter, QString::fromStdString(src->name));

        p.restore();
    }

    // 2. Draw Upper Zone (Frames / Slices over the Input Sources)
    auto frames = canvas->GetFrames();
    for (auto* frame : frames) {
        if (!frame || !frame->visible) continue;

        QRectF frameRect = CanvasToWidget(QRectF(frame->input.x, frame->input.y, frame->input.width, frame->input.height));
        bool isSel = (frame->id == selId);

        // Frame slice tint overlay
        p.fillRect(frameRect, isSel ? QColor(0, 210, 255, 35) : QColor(0, 150, 255, 18));
        p.setPen(QPen(isSel ? QColor("#00D2FF") : QColor("#2979FF"), isSel ? 2.5f : 1.5f));
        p.drawRect(frameRect);

        // Center Pill Badge: FRAME 1, FRAME 2...
        p.setBrush(QColor(16, 20, 28, 220));
        p.setPen(QPen(isSel ? QColor("#00D2FF") : QColor("#2979FF"), 1.0f));
        QRectF pillRect(frameRect.center().x() - 55, frameRect.center().y() - 14, 110, 28);
        p.drawRoundedRect(pillRect, 4, 4);

        p.setPen(QColor(isSel ? "#00D2FF" : "#2979FF"));
        p.setFont(QFont("Segoe UI", 10, QFont::Bold));
        p.drawText(pillRect, Qt::AlignCenter, QString::fromStdString(frame->name));

        // 8 Resize Handles if selected
        if (isSel) {
            float hs = 7.0f;
            p.setBrush(QColor("#00D2FF"));
            p.setPen(QPen(QColor("#000"), 1.0f));

            auto drawH = [&](float x, float y) {
                p.drawRect(QRectF(x - hs * 0.5f, y - hs * 0.5f, hs, hs));
            };

            drawH(frameRect.left(), frameRect.top());
            drawH(frameRect.center().x(), frameRect.top());
            drawH(frameRect.right(), frameRect.top());
            drawH(frameRect.right(), frameRect.center().y());
            drawH(frameRect.right(), frameRect.bottom());
            drawH(frameRect.center().x(), frameRect.bottom());
            drawH(frameRect.left(), frameRect.bottom());
            drawH(frameRect.left(), frameRect.center().y());
        }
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

        // Convert 4 corners to widget space
        QPointF cWidget[4];
        for (int i = 0; i < 4; ++i) {
            cWidget[i] = CanvasToWidget(QPointF(frame->output.corners[i].x, frame->output.corners[i].y));
        }

        // Polygon path
        QPolygonF poly;
        poly << cWidget[0] << cWidget[1] << cWidget[2] << cWidget[3];

        // Crop the input slice preserving exact UV alignment even if frame extends off-canvas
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

        // Draw quad outline
        p.setBrush(isSel ? QColor(0, 150, 255, 40) : QColor(0, 100, 200, 20));
        p.setPen(QPen(isSel ? QColor("#00D2FF") : QColor("#2979FF"), isSel ? 2.5f : 1.5f));
        p.drawPolygon(poly);

        // Center Pill Badge
        QPointF center = (cWidget[0] + cWidget[1] + cWidget[2] + cWidget[3]) * 0.25f;
        p.setBrush(QColor(16, 20, 28, 220));
        p.setPen(QPen(isSel ? QColor("#00D2FF") : QColor("#2979FF"), 1.0f));
        QRectF pillRect(center.x() - 55, center.y() - 14, 110, 28);
        p.drawRoundedRect(pillRect, 4, 4);

        p.setPen(QColor(isSel ? "#00D2FF" : "#2979FF"));
        p.setFont(QFont("Segoe UI", 10, QFont::Bold));
        p.drawText(pillRect, Qt::AlignCenter, QString::fromStdString(frame->name));

        // If subdivision mesh is active, draw interior grid lines
        if (frame->output.subdivision > 1) {
            int sub = frame->output.subdivision;
            int count = sub + 1;
            p.setPen(QPen(QColor(0, 210, 255, 120), 1.0f, Qt::DashLine));

            if (static_cast<int>(frame->output.grid_points.size()) == count * count) {
                // Horizontal lines
                for (int r = 0; r < count; ++r) {
                    for (int c = 0; c < count - 1; ++c) {
                        QPointF p1 = CanvasToWidget(QPointF(frame->output.grid_points[r * count + c].x, frame->output.grid_points[r * count + c].y));
                        QPointF p2 = CanvasToWidget(QPointF(frame->output.grid_points[r * count + (c + 1)].x, frame->output.grid_points[r * count + (c + 1)].y));
                        p.drawLine(p1, p2);
                    }
                }
                // Vertical lines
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
                // 4 Corner Control Handles (Circular Pins with glow)
                float radius = 7.0f;
                for (int i = 0; i < 4; ++i) {
                    p.setBrush(QColor("#00D2FF"));
                    p.setPen(QPen(QColor("#000"), 2.0f));
                    p.drawEllipse(cWidget[i], radius, radius);

                    p.setPen(QColor("#FFF"));
                    p.setFont(QFont("Segoe UI", 7, QFont::Bold));
                    p.drawText(QRectF(cWidget[i].x() - 10, cWidget[i].y() - 10, 20, 20), Qt::AlignCenter, QString::number(i + 1));
                }
            } else {
                // Transform Mode: Bounding Box
                QRectF bbox = poly.boundingRect();
                p.setPen(QPen(QColor("#00D2FF"), 1.0f, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawRect(bbox);

                float hs = 7.0f;
                p.setBrush(QColor("#00D2FF"));
                p.setPen(QPen(QColor("#000"), 1.0f));
                auto drawH = [&](float x, float y) {
                    p.drawRect(QRectF(x - hs * 0.5f, y - hs * 0.5f, hs, hs));
                };
                drawH(bbox.left(), bbox.top());
                drawH(bbox.center().x(), bbox.top());
                drawH(bbox.right(), bbox.top());
                drawH(bbox.right(), bbox.center().y());
                drawH(bbox.right(), bbox.bottom());
                drawH(bbox.center().x(), bbox.bottom());
                drawH(bbox.left(), bbox.bottom());
                drawH(bbox.left(), bbox.center().y());
            }
        }
    }
}

void InteractiveViewport::DrawSnapLines(QPainter& p) {
    if (!DisplayModel::Instance().IsSnappingEnabled()) return;

    p.setPen(QPen(QColor("#00E676"), 1.0f, Qt::DashLine));
    for (float x : active_snap_x_) {
        float screenX = x * zoom_ + pan_offset_.x();
        p.drawLine(QPointF(screenX, 0), QPointF(screenX, height()));
    }
    for (float y : active_snap_y_) {
        float screenY = y * zoom_ + pan_offset_.y();
        p.drawLine(QPointF(0, screenY), QPointF(width(), screenY));
    }
}

InteractiveViewport::HandleType InteractiveViewport::HitTestHandles(const QRectF& rect, const QPointF& canvasPos, float handleSize) const {
    float hs = handleSize / zoom_;
    auto inHandle = [&](float x, float y) {
        return QRectF(x - hs * 0.5f, y - hs * 0.5f, hs, hs).contains(canvasPos);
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

int InteractiveViewport::HitTestCorners(const Point2D corners[4], const QPointF& canvasPos, float handleRadius) const {
    float r = handleRadius / zoom_;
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

void InteractiveViewport::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        is_space_down_ = true;
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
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

    // Hand tool / Space + Left Click / Middle Click: PAN CANVAS
    if (is_space_down_ || is_hand_tool_mode_ || event->button() == Qt::MiddleButton || (event->modifiers() & Qt::AltModifier)) {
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
        if (selSrc) {
            QRectF srcRect(selSrc->input.x, selSrc->input.y, selSrc->input.width, selSrc->input.height);
            HandleType ht = HitTestHandles(srcRect, drag_start_canvas_, 12.0f);
            if (ht != HandleType::None) {
                drag_mode_ = DragMode::ResizeHandle;
                active_handle_ = ht;
                orig_input_ = selSrc->input;
                DisplayModel::Instance().PushUndoState("Resize Frame");
                return;
            }
        }

        // Hit test frames
        auto frames = canvas->GetFrames();
        for (auto* f : frames) {
            QRectF r(f->input.x, f->input.y, f->input.width, f->input.height);
            if (r.contains(drag_start_canvas_)) {
                DisplayModel::Instance().SelectSource(f->id);
                drag_mode_ = DragMode::MoveSource;
                orig_input_ = f->input;
                DisplayModel::Instance().PushUndoState("Move Frame");
                return;
            }
        }

        // Hit test input sources
        auto inputs = canvas->GetInputSources();
        for (auto* in : inputs) {
            QRectF r(in->input.x, in->input.y, in->input.width, in->input.height);
            if (r.contains(drag_start_canvas_)) {
                DisplayModel::Instance().SelectSource(in->id);
                drag_mode_ = DragMode::MoveSource;
                orig_input_ = in->input;
                DisplayModel::Instance().PushUndoState("Move Input Source");
                return;
            }
        }
    } else {
        // Canvas Output
        if (selSrc && IsFrameType(selSrc->type)) {
            OutputEditMode mode = DisplayModel::Instance().GetEditMode();
            if (mode == OutputEditMode::EditPoint) {
                int pinIdx = HitTestCorners(selSrc->output.corners, drag_start_canvas_, 14.0f);
                if (pinIdx >= 0) {
                    drag_mode_ = DragMode::MoveCornerPin;
                    active_pin_index_ = pinIdx;
                    orig_output_ = selSrc->output;
                    DisplayModel::Instance().PushUndoState("Move Corner Pin");
                    return;
                }
            } else {
                // Transform Mode
                QPolygonF poly;
                for (int i = 0; i < 4; ++i) poly << QPointF(selSrc->output.corners[i].x, selSrc->output.corners[i].y);
                QRectF bbox = poly.boundingRect();
                HandleType ht = HitTestHandles(bbox, drag_start_canvas_, 12.0f);
                if (ht != HandleType::None) {
                    drag_mode_ = DragMode::ResizeHandle;
                    active_handle_ = ht;
                    orig_output_ = selSrc->output;
                    DisplayModel::Instance().PushUndoState("Transform Output Quad");
                    return;
                }
                if (poly.containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_output_ = selSrc->output;
                    DisplayModel::Instance().PushUndoState("Move Output Frame");
                    return;
                }
            }
        }

        // Select other frames in output space
        auto frames = canvas->GetFrames();
        for (auto* f : frames) {
            QPolygonF poly;
            for (int i = 0; i < 4; ++i) poly << QPointF(f->output.corners[i].x, f->output.corners[i].y);
            if (poly.containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                DisplayModel::Instance().SelectSource(f->id);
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
        } else {
            bool handleHovered = false;
            if (activeTab == CanvasViewTab::Input && selSrc) {
                QRectF srcRect(selSrc->input.x, selSrc->input.y, selSrc->input.width, selSrc->input.height);
                HandleType ht = HitTestHandles(srcRect, currentCanvas, 12.0f);
                if (ht == HandleType::TL || ht == HandleType::BR) { setCursor(Qt::SizeFDiagCursor); handleHovered = true; }
                else if (ht == HandleType::TR || ht == HandleType::BL) { setCursor(Qt::SizeBDiagCursor); handleHovered = true; }
                else if (ht == HandleType::L || ht == HandleType::R) { setCursor(Qt::SizeHorCursor); handleHovered = true; }
                else if (ht == HandleType::T || ht == HandleType::B) { setCursor(Qt::SizeVerCursor); handleHovered = true; }
            } else if (activeTab == CanvasViewTab::Output && selSrc && IsFrameType(selSrc->type)) {
                OutputEditMode mode = DisplayModel::Instance().GetEditMode();
                if (mode == OutputEditMode::Transform) {
                    QPolygonF poly;
                    for (int i = 0; i < 4; ++i) poly << QPointF(selSrc->output.corners[i].x, selSrc->output.corners[i].y);
                    QRectF bbox = poly.boundingRect();
                    HandleType ht = HitTestHandles(bbox, currentCanvas, 12.0f);
                    if (ht == HandleType::TL || ht == HandleType::BR) { setCursor(Qt::SizeFDiagCursor); handleHovered = true; }
                    else if (ht == HandleType::TR || ht == HandleType::BL) { setCursor(Qt::SizeBDiagCursor); handleHovered = true; }
                    else if (ht == HandleType::L || ht == HandleType::R) { setCursor(Qt::SizeHorCursor); handleHovered = true; }
                    else if (ht == HandleType::T || ht == HandleType::B) { setCursor(Qt::SizeVerCursor); handleHovered = true; }
                } else {
                    int pinIdx = HitTestCorners(selSrc->output.corners, currentCanvas, 14.0f);
                    if (pinIdx >= 0) { setCursor(Qt::CrossCursor); handleHovered = true; }
                }
            }
            if (!handleHovered) {
                setCursor(Qt::ArrowCursor);
            }
        }
        return;
    }

    QPointF delta = currentCanvas - drag_start_canvas_;

    if (drag_mode_ == DragMode::MoveSource) {
        if (activeTab == CanvasViewTab::Input) {
            float newX = orig_input_.x + delta.x();
            float newY = orig_input_.y + delta.y();

            // Snapping
            if (DisplayModel::Instance().IsSnappingEnabled()) {
                active_snap_x_.clear();
                active_snap_y_.clear();
                float snapDist = DisplayModel::Instance().GetConfig().snap_distance;

                // Snap to left edge
                if (std::fabs(newX) < snapDist) { newX = 0; active_snap_x_.push_back(0); }
                // Snap to top edge
                if (std::fabs(newY) < snapDist) { newY = 0; active_snap_y_.push_back(0); }
                // Snap to right edge
                if (std::fabs(newX + selSrc->input.width - canvas->width) < snapDist) {
                    newX = canvas->width - selSrc->input.width;
                    active_snap_x_.push_back(canvas->width);
                }
            }

            selSrc->input.x = newX;
            selSrc->input.y = newY;
            DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, selSrc->input);
        } else {
            // Move Output Frame
            for (int i = 0; i < 4; ++i) {
                selSrc->output.corners[i].x = orig_output_.corners[i].x + delta.x();
                selSrc->output.corners[i].y = orig_output_.corners[i].y + delta.y();
            }
            selSrc->output.RebuildGridPoints();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, selSrc->output);
        }
        update();
    } else if (drag_mode_ == DragMode::ResizeHandle) {
        if (activeTab == CanvasViewTab::Input) {
            float newX = orig_input_.x;
            float newY = orig_input_.y;
            float newW = orig_input_.width;
            float newH = orig_input_.height;

            switch (active_handle_) {
            case HandleType::R:  newW = std::max(10.0f, orig_input_.width + static_cast<float>(delta.x())); break;
            case HandleType::B:  newH = std::max(10.0f, orig_input_.height + static_cast<float>(delta.y())); break;
            case HandleType::BR:
                newW = std::max(10.0f, orig_input_.width + static_cast<float>(delta.x()));
                newH = std::max(10.0f, orig_input_.height + static_cast<float>(delta.y()));
                break;
            case HandleType::L:
                newX = orig_input_.x + delta.x();
                newW = std::max(10.0f, orig_input_.width - static_cast<float>(delta.x()));
                break;
            case HandleType::T:
                newY = orig_input_.y + delta.y();
                newH = std::max(10.0f, orig_input_.height - static_cast<float>(delta.y()));
                break;
            case HandleType::TL:
                newX = orig_input_.x + delta.x();
                newY = orig_input_.y + delta.y();
                newW = std::max(10.0f, orig_input_.width - static_cast<float>(delta.x()));
                newH = std::max(10.0f, orig_input_.height - static_cast<float>(delta.y()));
                break;
            case HandleType::TR:
                newY = orig_input_.y + delta.y();
                newW = std::max(10.0f, orig_input_.width + static_cast<float>(delta.x()));
                newH = std::max(10.0f, orig_input_.height - static_cast<float>(delta.y()));
                break;
            case HandleType::BL:
                newX = orig_input_.x + delta.x();
                newW = std::max(10.0f, orig_input_.width - static_cast<float>(delta.x()));
                newH = std::max(10.0f, orig_input_.height + static_cast<float>(delta.y()));
                break;
            default: break;
            }

            selSrc->input.x = newX;
            selSrc->input.y = newY;
            selSrc->input.width = newW;
            selSrc->input.height = newH;
            DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, selSrc->input);
            update();
        } else {
            // Output Transform Mode: Scale the 4 corners of the quad
            float minX = orig_output_.corners[0].x;
            float maxX = minX;
            float minY = orig_output_.corners[0].y;
            float maxY = minY;
            for (int i = 1; i < 4; ++i) {
                minX = std::min(minX, orig_output_.corners[i].x);
                maxX = std::max(maxX, orig_output_.corners[i].x);
                minY = std::min(minY, orig_output_.corners[i].y);
                maxY = std::max(maxY, orig_output_.corners[i].y);
            }
            float origW = std::max(1.0f, maxX - minX);
            float origH = std::max(1.0f, maxY - minY);

            float anchorX = minX;
            float anchorY = minY;
            float newW = origW;
            float newH = origH;

            switch (active_handle_) {
            case HandleType::BR:
                anchorX = minX; anchorY = minY;
                newW = std::max(10.0f, origW + static_cast<float>(delta.x()));
                newH = std::max(10.0f, origH + static_cast<float>(delta.y()));
                break;
            case HandleType::BL:
                anchorX = maxX; anchorY = minY;
                newW = std::max(10.0f, origW - static_cast<float>(delta.x()));
                newH = std::max(10.0f, origH + static_cast<float>(delta.y()));
                break;
            case HandleType::TR:
                anchorX = minX; anchorY = maxY;
                newW = std::max(10.0f, origW + static_cast<float>(delta.x()));
                newH = std::max(10.0f, origH - static_cast<float>(delta.y()));
                break;
            case HandleType::TL:
                anchorX = maxX; anchorY = maxY;
                newW = std::max(10.0f, origW - static_cast<float>(delta.x()));
                newH = std::max(10.0f, origH - static_cast<float>(delta.y()));
                break;
            case HandleType::R:
                anchorX = minX; anchorY = minY;
                newW = std::max(10.0f, origW + static_cast<float>(delta.x()));
                newH = origH;
                break;
            case HandleType::L:
                anchorX = maxX; anchorY = minY;
                newW = std::max(10.0f, origW - static_cast<float>(delta.x()));
                newH = origH;
                break;
            case HandleType::B:
                anchorX = minX; anchorY = minY;
                newW = origW;
                newH = std::max(10.0f, origH + static_cast<float>(delta.y()));
                break;
            case HandleType::T:
                anchorX = minX; anchorY = maxY;
                newW = origW;
                newH = std::max(10.0f, origH - static_cast<float>(delta.y()));
                break;
            default:
                break;
            }

            float scaleX = newW / origW;
            float scaleY = newH / origH;

            for (int i = 0; i < 4; ++i) {
                selSrc->output.corners[i].x = anchorX + (orig_output_.corners[i].x - anchorX) * scaleX;
                selSrc->output.corners[i].y = anchorY + (orig_output_.corners[i].y - anchorY) * scaleY;
            }
            selSrc->output.UpdateDerivedTransform();
            selSrc->output.RebuildGridPoints();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, selSrc->output);
            update();
        }
    } else if (drag_mode_ == DragMode::MoveCornerPin) {
        if (active_pin_index_ >= 0 && active_pin_index_ < 4) {
            selSrc->output.corners[active_pin_index_].x = orig_output_.corners[active_pin_index_].x + delta.x();
            selSrc->output.corners[active_pin_index_].y = orig_output_.corners[active_pin_index_].y + delta.y();
            selSrc->output.UpdateDerivedTransform();
            selSrc->output.RebuildGridPoints();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, selSrc->output);
            update();
        }
    }
}

void InteractiveViewport::mouseReleaseEvent(QMouseEvent*) {
    drag_mode_ = DragMode::None;
    active_handle_ = HandleType::None;
    active_pin_index_ = -1;
    active_snap_x_.clear();
    active_snap_y_.clear();
    setCursor((is_space_down_ || is_hand_tool_mode_) ? Qt::OpenHandCursor : Qt::ArrowCursor);
    update();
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
