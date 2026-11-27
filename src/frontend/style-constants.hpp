#pragma once

#include <QColor>
#include <QEvent>
#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPushButton>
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

class MiniIconButton : public QPushButton {
public:
    enum class IconType {
        Add, Delete, Up, Down, Snap, Undo, Redo, Menu, Reset, Hand,
        EyeVisible, EyeHidden, LockClosed, LockOpen
    };

    explicit MiniIconButton(IconType type, QWidget* parent = nullptr, bool frameless = false)
        : QPushButton(parent), type_(type), frameless_(frameless)
    {
        setFixedSize(frameless ? 20 : 24, frameless ? 20 : 24);
        setCursor(Qt::PointingHandCursor);
        setFlat(true);
    }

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
        QPushButton::changeEvent(event);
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
            QRect r = rect().adjusted(1, 1, -1, -1);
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
            p.drawRoundedRect(r, 3, 3);
        } else if (underMouse()) {
            QColor hoverFill = pal.color(QPalette::WindowText);
            hoverFill.setAlpha(32);
            p.setBrush(hoverFill);
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 3, 3);
        }

        QColor iconColor = active_ ? pal.color(QPalette::HighlightedText) : pal.color(QPalette::ButtonText);
        if (!isEnabled()) {
            iconColor = pal.color(QPalette::Disabled, QPalette::ButtonText);
        } else if (type_ == IconType::EyeHidden || type_ == IconType::LockOpen) {
            iconColor = pal.color(QPalette::WindowText);
            iconColor.setAlpha(underMouse() ? 220 : 120);
        }

        p.setPen(QPen(iconColor, 1.5f, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);

        int cx = width() / 2;
        int cy = height() / 2;

        switch (type_) {
        case IconType::Add:
            p.drawLine(cx - 4, cy, cx + 4, cy);
            p.drawLine(cx, cy - 4, cx, cy + 4);
            break;
        case IconType::Delete:
            p.drawLine(cx - 4, cy - 3, cx + 4, cy - 3);
            p.drawLine(cx - 2, cy - 5, cx + 2, cy - 5);
            p.drawRect(cx - 3, cy - 3, 6, 8);
            p.drawLine(cx - 1, cy - 1, cx - 1, cy + 3);
            p.drawLine(cx + 1, cy - 1, cx + 1, cy + 3);
            break;
        case IconType::Up:
            p.drawLine(cx - 4, cy + 2, cx, cy - 2);
            p.drawLine(cx, cy - 2, cx + 4, cy + 2);
            break;
        case IconType::Down:
            p.drawLine(cx - 4, cy - 2, cx, cy + 2);
            p.drawLine(cx, cy + 2, cx + 4, cy - 2);
            break;
        case IconType::Snap: {
            p.drawArc(cx - 4, cy - 4, 8, 8, 0, 180 * 16);
            p.drawLine(cx - 4, cy, cx - 4, cy + 4);
            p.drawLine(cx + 4, cy, cx + 4, cy + 4);
            p.setPen(QPen(iconColor, 2.0f, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(cx - 4, cy + 3, cx - 4, cy + 5);
            p.drawLine(cx + 4, cy + 3, cx + 4, cy + 5);
            break;
        }
        case IconType::Undo:
            p.drawLine(cx + 4, cy - 3, cx - 2, cy - 3);
            p.drawLine(cx - 2, cy - 3, cx + 1, cy - 6);
            p.drawLine(cx - 2, cy - 3, cx + 1, cy);
            p.drawArc(cx - 2, cy - 3, 7, 7, 90 * 16, -180 * 16);
            break;
        case IconType::Redo:
            p.drawLine(cx - 4, cy - 3, cx + 2, cy - 3);
            p.drawLine(cx + 2, cy - 3, cx - 1, cy - 6);
            p.drawLine(cx + 2, cy - 3, cx - 1, cy);
            p.drawArc(cx - 5, cy - 3, 7, 7, 90 * 16, 180 * 16);
            break;
        case IconType::Menu:
            p.drawLine(cx - 4, cy - 4, cx + 4, cy - 4);
            p.drawLine(cx - 4, cy, cx + 4, cy);
            p.drawLine(cx - 4, cy + 4, cx + 4, cy + 4);
            break;
        case IconType::Reset:
            p.drawArc(cx - 4, cy - 4, 8, 8, 45 * 16, 270 * 16);
            p.drawLine(cx + 1, cy - 5, cx + 4, cy - 3);
            p.drawLine(cx + 4, cy - 3, cx + 1, cy - 1);
            break;
        case IconType::Hand:
            p.drawLine(cx - 3, cy - 5, cx - 3, cy + 1);
            p.drawLine(cx - 1, cy - 6, cx - 1, cy + 1);
            p.drawLine(cx + 1, cy - 5, cx + 1, cy + 1);
            p.drawLine(cx + 3, cy - 3, cx + 3, cy + 1);
            p.drawLine(cx - 5, cy, cx - 3, cy + 1);
            p.drawArc(cx - 4, cy - 1, 8, 6, 180 * 16, 180 * 16);
            break;
        case IconType::EyeVisible:
        case IconType::EyeHidden: {
            QPainterPath eye;
            eye.moveTo(cx - 6, cy);
            eye.quadTo(cx, cy - 5, cx + 6, cy);
            eye.quadTo(cx, cy + 5, cx - 6, cy);
            p.drawPath(eye);
            if (type_ == IconType::EyeVisible) {
                p.setBrush(iconColor);
                p.drawEllipse(QPoint(cx, cy), 2, 2);
            } else {
                p.drawLine(cx - 5, cy + 4, cx + 5, cy - 4);
            }
            break;
        }
        case IconType::LockClosed: {
            p.setBrush(iconColor);
            p.drawRoundedRect(cx - 4, cy - 1, 8, 6, 1, 1);
            p.setBrush(Qt::NoBrush);
            p.drawArc(cx - 3, cy - 5, 6, 6, 0, 180 * 16);
            break;
        }
        case IconType::LockOpen:
            p.drawRoundedRect(cx - 4, cy - 1, 8, 6, 1, 1);
            p.drawArc(cx - 1, cy - 6, 6, 6, 0, 180 * 16);
            break;
        }
    }

private:
    IconType type_;
    bool frameless_ = false;
    bool active_ = false;
};

} // namespace AeriaDisplay
