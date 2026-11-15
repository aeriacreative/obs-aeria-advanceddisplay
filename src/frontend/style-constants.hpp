#pragma once

#include <QString>
#include <QColor>
#include <QPushButton>
#include <QPainter>
#include <QMenu>

namespace AeriaDisplay {

// ─── Theme Colors ───────────────────────────────────────────────────────────
static const QString kColorBgDark       = "#121418";
static const QString kColorPanelBg      = "#1C202A";
static const QString kColorPanelHeader  = "#181B24";
static const QString kColorCardHover    = "#282E3C";
static const QString kColorCardSelected = "#222A38";
static const QString kColorAccentCyan   = "#00D2FF";
static const QString kColorAccentGreen  = "#00E676";
static const QString kColorAccentRed    = "#FF1744";
static const QString kColorBorder       = "#363E52";
static const QString kColorTextDim      = "#7C88A1";
static const QString kColorTextBright   = "#FFFFFF";

// ─── Signature Menu Stylesheet ──────────────────────────────────────────────
static const QString kMenuStylesheet =
    "QMenu { background: #1C202A; color: #FFF; border: 1px solid #363E52; font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; padding: 4px; }"
    "QMenu::item { padding: 5px 18px 5px 12px; border-radius: 2px; font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; }"
    "QMenu::item:selected { background: #00D2FF; color: #000; }"
    "QMenu::separator { height: 1px; background: #2E3648; margin: 4px 0; }";

// ─── Vector Painted Buttons ────────────────────────────────────────────────

class MiniIconButton : public QPushButton {
public:
    enum class IconType { Add, Delete, Up, Down, Snap, Undo, Redo, Menu, Reset, Hand };

    explicit MiniIconButton(IconType type, QWidget* parent = nullptr)
        : QPushButton(parent), type_(type)
    {
        setFixedSize(22, 22);
        setCursor(Qt::PointingHandCursor);
        setStyleSheet("QPushButton { border: none; background: transparent; padding: 0px; margin: 0px; }");
    }

    void SetActive(bool active) {
        if (active_ != active) {
            active_ = active;
            update();
        }
    }
    bool IsActive() const { return active_; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        QRect r = rect().adjusted(1, 1, -1, -1);
        QColor bg = isDown() ? QColor("#141720") : (underMouse() ? QColor("#282E3C") : (active_ ? QColor("#1B3040") : QColor("#1C202A")));
        QColor border = active_ ? QColor(kColorAccentCyan) : (underMouse() ? QColor(kColorAccentCyan) : QColor(kColorBorder));

        p.setBrush(bg);
        p.setPen(border);
        p.drawRoundedRect(r, 3, 3);

        QColor iconColor = active_ ? QColor(kColorAccentCyan) : (underMouse() ? QColor(kColorAccentCyan) : QColor("#E0E0E0"));
        p.setPen(QPen(iconColor, 1.8f));

        int cx = width() / 2;
        int cy = height() / 2;

        switch (type_) {
        case IconType::Add:
            p.drawLine(cx - 4, cy, cx + 4, cy);
            p.drawLine(cx, cy - 4, cx, cy + 4);
            break;
        case IconType::Delete:
            p.setPen(QPen(underMouse() ? QColor(kColorAccentRed) : QColor("#C0C0C0"), 1.8f));
            p.drawLine(cx - 4, cy - 4, cx + 4, cy + 4);
            p.drawLine(cx + 4, cy - 4, cx - 4, cy + 4);
            break;
        case IconType::Up:
            p.drawLine(cx - 4, cy + 2, cx, cy - 2);
            p.drawLine(cx, cy - 2, cx + 4, cy + 2);
            break;
        case IconType::Down:
            p.drawLine(cx - 4, cy - 2, cx, cy + 2);
            p.drawLine(cx, cy + 2, cx + 4, cy - 2);
            break;
        case IconType::Snap:
            p.drawRect(cx - 4, cy - 4, 8, 8);
            p.drawLine(cx - 4, cy, cx + 4, cy);
            p.drawLine(cx, cy - 4, cx, cy + 4);
            break;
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
            // 4 fingers + palm
            p.drawLine(cx - 3, cy - 5, cx - 3, cy + 1);
            p.drawLine(cx - 1, cy - 6, cx - 1, cy + 1);
            p.drawLine(cx + 1, cy - 5, cx + 1, cy + 1);
            p.drawLine(cx + 3, cy - 3, cx + 3, cy + 1);
            // Thumb
            p.drawLine(cx - 5, cy, cx - 3, cy + 1);
            // Palm base
            p.drawArc(cx - 4, cy - 1, 8, 6, 180 * 16, 180 * 16);
            break;
        }
    }

private:
    IconType type_;
    bool active_ = false;
};

} // namespace AeriaDisplay
