#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPushButton>
#include <QSizePolicy>
#include <QStyle>
#include <QWidget>
#include <obs-frontend-api.h>
#include <util/config-file.h>

namespace AeriaDisplay {

inline void RepolishWidget(QWidget* w) {
    if (!w || !w->style()) return;
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

inline QLabel* CreateSectionTitleLabel(const QString& text, QWidget* parent = nullptr) {
    auto* lbl = new QLabel(text, parent);
    lbl->setFrameShape(QFrame::StyledPanel);
    lbl->setAutoFillBackground(true);
    lbl->setBackgroundRole(QPalette::Button);
    lbl->setMargin(4);
    QFont f = lbl->font();
    f.setBold(true);
    lbl->setFont(f);
    return lbl;
}

inline void GetObsAccessibilityColors(QColor& outRed, QColor& outGreen, QColor& outBlue) {
    outRed = QColor(255, 0, 0);
    outGreen = QColor(0, 224, 64);
    outBlue = QColor(43, 92, 214);

    config_t* cfg = obs_frontend_get_user_config();
    if (!cfg) return;

    auto decodeColor = [](uint64_t val, const QColor& fallback) -> QColor {
        if (val == 0) return fallback;
        int r = static_cast<int>(val & 0xFF);
        int g = static_cast<int>((val >> 8) & 0xFF);
        int b = static_cast<int>((val >> 16) & 0xFF);
        return QColor(r, g, b);
    };

    if (config_has_user_value(cfg, "Accessibility", "SelectRed")) {
        outRed = decodeColor(static_cast<uint64_t>(config_get_int(cfg, "Accessibility", "SelectRed")), outRed);
    }
    if (config_has_user_value(cfg, "Accessibility", "SelectGreen")) {
        outGreen = decodeColor(static_cast<uint64_t>(config_get_int(cfg, "Accessibility", "SelectGreen")), outGreen);
    }
    if (config_has_user_value(cfg, "Accessibility", "SelectBlue")) {
        outBlue = decodeColor(static_cast<uint64_t>(config_get_int(cfg, "Accessibility", "SelectBlue")), outBlue);
    }
}

// ─── Palette-Aware Vector Icon Button (Adapts to any active OBS Theme) ───────

class MiniIconButton : public QAbstractButton {
public:
    enum class IconType {
        Add, Delete, Up, Down, Snap, Undo, Redo, Menu, Reset, Hand,
        ZoomOut, ZoomIn,
        EyeVisible, EyeHidden, LockClosed, LockOpen
    };

    explicit MiniIconButton(IconType type, QWidget* parent = nullptr, bool frameless = false)
        : QAbstractButton(parent), type_(type), frameless_(frameless),
          size_px_(frameless ? 22 : 26)
    {
        setFixedSize(size_px_, size_px_);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setAttribute(Qt::WA_Hover, true);
        setCursor(Qt::PointingHandCursor);
    }

    QSize sizeHint() const override { return QSize(size_px_, size_px_); }
    QSize minimumSizeHint() const override { return QSize(size_px_, size_px_); }

    void SetActive(bool active) {
        if (active_ != active) {
            active_ = active;
            update();
        }
    }
    bool IsActive() const { return active_; }

    void SetIconType(IconType t) {
        if (type_ != t) {
            type_ = t;
            update();
        }
    }

protected:
    void changeEvent(QEvent* event) override {
        QAbstractButton::changeEvent(event);
        if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
            update();
        }
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        const QPalette pal = palette();
        const QColor winBg = pal.color(QPalette::Window);
        const bool isLightTheme = (winBg.lightness() > 128);

        const QColor btnBase = pal.color(QPalette::Button);
        const QColor highlight = pal.color(QPalette::Highlight);
        const QColor borderNormal = pal.color(QPalette::Mid);

        if (!frameless_) {
            QRectF r(0.5, 0.5, width() - 1.0, height() - 1.0);
            QColor bg = btnBase;
            QColor border = borderNormal;
            if (!isEnabled()) {
                bg = pal.color(QPalette::Disabled, QPalette::Button);
            } else if (isDown()) {
                bg = pal.color(QPalette::Dark);
            } else if (active_) {
                bg = highlight;
                border = highlight.lighter(115);
            } else if (underMouse()) {
                bg = isLightTheme ? btnBase.darker(108) : btnBase.lighter(120);
                border = pal.color(QPalette::WindowText);
                border.setAlpha(110);
            }
            p.setBrush(bg);
            p.setPen(border);
            p.drawRoundedRect(r, 3.0, 3.0);
        } else if (underMouse()) {
            QColor hoverFill = pal.color(QPalette::WindowText);
            hoverFill.setAlpha(36);
            p.setBrush(hoverFill);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(QRectF(1.0, 1.0, width() - 2.0, height() - 2.0), 3.0, 3.0);
        }

        QColor iconColor = active_ ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::ButtonText);
        if (!isEnabled()) {
            iconColor = pal.color(QPalette::Disabled, QPalette::ButtonText);
        } else if (type_ == IconType::EyeHidden || type_ == IconType::LockOpen) {
            iconColor = pal.color(QPalette::WindowText);
            iconColor.setAlpha(underMouse() ? 230 : 155);
        }

        p.setPen(QPen(iconColor, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);

        const qreal cx = width() * 0.5;
        const qreal cy = height() * 0.5;

        switch (type_) {
        case IconType::Add:
        case IconType::ZoomIn:
            p.drawLine(QPointF(cx - 4.5, cy), QPointF(cx + 4.5, cy));
            p.drawLine(QPointF(cx, cy - 4.5), QPointF(cx, cy + 4.5));
            break;
        case IconType::ZoomOut:
            p.drawLine(QPointF(cx - 4.5, cy), QPointF(cx + 4.5, cy));
            break;
        case IconType::Delete:
            p.drawLine(QPointF(cx - 4.5, cy - 3.0), QPointF(cx + 4.5, cy - 3.0));
            p.drawLine(QPointF(cx - 2.0, cy - 5.0), QPointF(cx + 2.0, cy - 5.0));
            p.drawRect(QRectF(cx - 3.2, cy - 3.0, 6.4, 8.0));
            p.drawLine(QPointF(cx - 1.2, cy - 0.8), QPointF(cx - 1.2, cy + 3.0));
            p.drawLine(QPointF(cx + 1.2, cy - 0.8), QPointF(cx + 1.2, cy + 3.0));
            break;
        case IconType::Up:
            p.drawLine(QPointF(cx - 4.0, cy + 2.0), QPointF(cx, cy - 2.0));
            p.drawLine(QPointF(cx, cy - 2.0), QPointF(cx + 4.0, cy + 2.0));
            break;
        case IconType::Down:
            p.drawLine(QPointF(cx - 4.0, cy - 2.0), QPointF(cx, cy + 2.0));
            p.drawLine(QPointF(cx, cy + 2.0), QPointF(cx + 4.0, cy - 2.0));
            break;
        case IconType::Snap: {
            p.drawArc(QRectF(cx - 4.0, cy - 4.5, 8.0, 8.0), 0, 180 * 16);
            p.drawLine(QPointF(cx - 4.0, cy - 0.5), QPointF(cx - 4.0, cy + 4.0));
            p.drawLine(QPointF(cx + 4.0, cy - 0.5), QPointF(cx + 4.0, cy + 4.0));
            p.setPen(QPen(iconColor, 2.0, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(QPointF(cx - 4.0, cy + 3.0), QPointF(cx - 4.0, cy + 5.0));
            p.drawLine(QPointF(cx + 4.0, cy + 3.0), QPointF(cx + 4.0, cy + 5.0));
            break;
        }
        case IconType::Undo:
            p.drawLine(QPointF(cx + 4.0, cy - 3.0), QPointF(cx - 2.0, cy - 3.0));
            p.drawLine(QPointF(cx - 2.0, cy - 3.0), QPointF(cx + 1.0, cy - 6.0));
            p.drawLine(QPointF(cx - 2.0, cy - 3.0), QPointF(cx + 1.0, cy));
            p.drawArc(QRectF(cx - 2.0, cy - 3.0, 7.0, 7.0), 90 * 16, -180 * 16);
            break;
        case IconType::Redo:
            p.drawLine(QPointF(cx - 4.0, cy - 3.0), QPointF(cx + 2.0, cy - 3.0));
            p.drawLine(QPointF(cx + 2.0, cy - 3.0), QPointF(cx - 1.0, cy - 6.0));
            p.drawLine(QPointF(cx + 2.0, cy - 3.0), QPointF(cx - 1.0, cy));
            p.drawArc(QRectF(cx - 5.0, cy - 3.0, 7.0, 7.0), 90 * 16, 180 * 16);
            break;
        case IconType::Menu:
            p.drawLine(QPointF(cx - 4.5, cy - 4.0), QPointF(cx + 4.5, cy - 4.0));
            p.drawLine(QPointF(cx - 4.5, cy), QPointF(cx + 4.5, cy));
            p.drawLine(QPointF(cx - 4.5, cy + 4.0), QPointF(cx + 4.5, cy + 4.0));
            break;
        case IconType::Reset:
            p.drawArc(QRectF(cx - 4.0, cy - 4.0, 8.0, 8.0), 45 * 16, 270 * 16);
            p.drawLine(QPointF(cx + 1.0, cy - 5.0), QPointF(cx + 4.0, cy - 3.0));
            p.drawLine(QPointF(cx + 4.0, cy - 3.0), QPointF(cx + 1.0, cy - 1.0));
            break;
        case IconType::Hand:
            p.drawLine(QPointF(cx - 3.0, cy - 5.0), QPointF(cx - 3.0, cy + 1.0));
            p.drawLine(QPointF(cx - 1.0, cy - 6.0), QPointF(cx - 1.0, cy + 1.0));
            p.drawLine(QPointF(cx + 1.0, cy - 5.0), QPointF(cx + 1.0, cy + 1.0));
            p.drawLine(QPointF(cx + 3.0, cy - 3.0), QPointF(cx + 3.0, cy + 1.0));
            p.drawLine(QPointF(cx - 5.0, cy), QPointF(cx - 3.0, cy + 1.0));
            p.drawArc(QRectF(cx - 4.0, cy - 1.0, 8.0, 6.0), 180 * 16, 180 * 16);
            break;
        case IconType::EyeVisible:
        case IconType::EyeHidden: {
            QPainterPath eye;
            eye.moveTo(cx - 6.5, cy);
            eye.quadTo(cx, cy - 5.5, cx + 6.5, cy);
            eye.quadTo(cx, cy + 5.5, cx - 6.5, cy);
            p.drawPath(eye);
            if (type_ == IconType::EyeVisible) {
                p.setBrush(iconColor);
                p.setPen(Qt::NoPen);
                p.drawEllipse(QPointF(cx, cy), 2.2, 2.2);
            } else {
                p.drawLine(QPointF(cx - 5.2, cy + 4.4), QPointF(cx + 5.2, cy - 4.4));
            }
            break;
        }
        case IconType::LockClosed: {
            p.setBrush(iconColor);
            p.drawRoundedRect(QRectF(cx - 4.2, cy - 0.5, 8.4, 6.2), 1.4, 1.4);
            p.setBrush(Qt::NoBrush);
            p.drawArc(QRectF(cx - 2.8, cy - 5.5, 5.6, 5.6), 0, 180 * 16);
            p.drawLine(QPointF(cx - 2.8, cy - 2.7), QPointF(cx - 2.8, cy - 0.5));
            p.drawLine(QPointF(cx + 2.8, cy - 2.7), QPointF(cx + 2.8, cy - 0.5));
            break;
        }
        case IconType::LockOpen:
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(cx - 4.2, cy - 0.5, 8.4, 6.2), 1.4, 1.4);
            p.drawArc(QRectF(cx - 0.6, cy - 6.0, 5.6, 5.6), 0, 180 * 16);
            p.drawLine(QPointF(cx - 0.6, cy - 3.2), QPointF(cx - 0.6, cy - 0.5));
            break;
        }
    }

private:
    IconType type_;
    bool frameless_ = false;
    bool active_ = false;
    int size_px_ = 26;
};

} // namespace AeriaDisplay
