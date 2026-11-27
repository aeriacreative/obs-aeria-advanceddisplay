#pragma once

#include <QString>
#include <QColor>
#include <QPushButton>
#include <QPainter>
#include <QPainterPath>
#include <QMenu>

namespace AeriaDisplay {

// ─── OBS Studio Native Dark (Yami) Palette ─────────────────────────────────
static const QString kColorBgDark        = "#1D2026";
static const QString kColorPanelBg       = "#23262E";
static const QString kColorPanelHeader   = "#272B34";
static const QString kColorControlBg     = "#2C303A";
static const QString kColorCardHover     = "#373C48";
static const QString kColorCardSelected  = "#2B5CD6"; // OBS Yami selection blue
static const QString kColorSelectionHover= "#3B6FE6";
static const QString kColorAccentRed     = "#E5252A"; // OBS preview transform red
static const QString kColorAccentGreen   = "#2E7D32"; // Muted status green
static const QString kColorCropGreen     = "#00E040"; // OBS crop edge green
static const QString kColorBorder        = "#3A3F4B";
static const QString kColorTextDim       = "#9BA1AD";
static const QString kColorTextBright    = "#E6E8EC";

// ─── Shared Native OBS Stylesheets ─────────────────────────────────────────
static const QString kMenuStylesheet =
    "QMenu { background: #23262E; color: #E6E8EC; border: 1px solid #3A3F4B; font-family: 'Segoe UI', sans-serif; font-size: 11px; padding: 4px; }"
    "QMenu::item { padding: 5px 22px 5px 12px; border-radius: 2px; }"
    "QMenu::item:selected { background: #2B5CD6; color: #FFFFFF; }"
    "QMenu::item:disabled { color: #6B7280; background: transparent; }"
    "QMenu::separator { height: 1px; background: #3A3F4B; margin: 4px 0; }";

static const QString kPanelTitleStylesheet =
    "font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; color: #E6E8EC; "
    "background: #272B34; padding: 4px 8px; border: 1px solid #3A3F4B; border-radius: 3px;";

static const QString kListStylesheet =
    "QListWidget { background: #23262E; color: #E6E8EC; border: 1px solid #3A3F4B; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 11px; padding: 2px; outline: 0; }"
    "QListWidget::item { padding: 4px 6px; border-radius: 2px; margin-bottom: 1px; }"
    "QListWidget::item:hover { background: #2F3440; }"
    "QListWidget::item:selected { background: #2B5CD6; color: #FFFFFF; }";

static const QString kButtonStylesheet =
    "QPushButton { background: #2C303A; color: #E6E8EC; border: 1px solid #3A3F4B; border-radius: 3px; padding: 3px 10px; font-family: 'Segoe UI', sans-serif; font-size: 11px; }"
    "QPushButton:hover { background: #373C48; border-color: #4D5466; }"
    "QPushButton:pressed { background: #1E2128; }"
    "QPushButton:disabled { background: #23262E; color: #6B7280; border-color: #2E323D; }";

static const QString kToggleButtonStylesheet =
    "QPushButton { background: #2C303A; color: #B8BEC9; border: 1px solid #3A3F4B; border-radius: 3px; padding: 3px 10px; font-family: 'Segoe UI', sans-serif; font-size: 11px; }"
    "QPushButton:hover { background: #373C48; color: #FFFFFF; }"
    "QPushButton:checked { background: #2B5CD6; color: #FFFFFF; border-color: #3B6FE6; font-weight: bold; }"
    "QPushButton:disabled { background: #23262E; color: #6B7280; border-color: #2E323D; }";

static const QString kPrimaryButtonStylesheet =
    "QPushButton { background: #2B5CD6; color: #FFFFFF; border: 1px solid #3B6FE6; border-radius: 3px; padding: 3px 14px; font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; }"
    "QPushButton:hover { background: #3B6FE6; }"
    "QPushButton:pressed { background: #224AB0; }";

static const QString kSpinBoxStylesheet =
    "QSpinBox, QDoubleSpinBox { background: #1E2128; color: #E6E8EC; border: 1px solid #3A3F4B; border-radius: 3px; padding: 2px 4px; font-family: 'Segoe UI', sans-serif; font-size: 10px; }"
    "QSpinBox:focus, QDoubleSpinBox:focus { border-color: #3B6FE6; }"
    "QSpinBox:disabled, QDoubleSpinBox:disabled { background: #1A1C22; color: #6B7280; border-color: #2D313B; }";

static const QString kComboBoxStylesheet =
    "QComboBox { background: #2C303A; color: #E6E8EC; border: 1px solid #3A3F4B; border-radius: 3px; padding: 3px 6px; font-family: 'Segoe UI', sans-serif; font-size: 10px; }"
    "QComboBox:hover { background: #373C48; border-color: #4D5466; }"
    "QComboBox::drop-down { border: none; width: 16px; }"
    "QComboBox QAbstractItemView { background: #23262E; color: #E6E8EC; border: 1px solid #3A3F4B; selection-background-color: #2B5CD6; selection-color: #FFFFFF; }";

static const QString kSplitterStylesheet =
    "QSplitter::handle { background: #2B2F39; }"
    "QSplitter::handle:hover { background: #4E5669; }";

// ─── Vector Painted Buttons ────────────────────────────────────────────────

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
        setStyleSheet("QPushButton { border: none; background: transparent; padding: 0px; margin: 0px; }");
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
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        if (!frameless_) {
            QRect r = rect().adjusted(1, 1, -1, -1);
            QColor bg = isDown() ? QColor("#1E2128")
                      : (active_ ? QColor("#2B5CD6")
                      : (underMouse() ? QColor("#373C48") : QColor("#2C303A")));
            QColor border = active_ ? QColor("#4A7BF7")
                          : (underMouse() ? QColor("#4D5466") : QColor("#3A3F4B"));
            p.setBrush(bg);
            p.setPen(border);
            p.drawRoundedRect(r, 3, 3);
        } else if (underMouse()) {
            p.setBrush(QColor(255, 255, 255, 28));
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 3, 3);
        }

        QColor iconColor = active_ ? QColor("#FFFFFF")
                         : (underMouse() ? QColor("#FFFFFF") : QColor("#C8CDD6"));
        if (type_ == IconType::EyeHidden || type_ == IconType::LockOpen) {
            iconColor = underMouse() ? QColor("#D8DCE2") : QColor("#7C8391");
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
            // Simple OBS-style trash can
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
            // Clear U-shaped Magnet icon
            p.drawArc(cx - 4, cy - 4, 8, 8, 0, 180 * 16);
            p.drawLine(cx - 4, cy, cx - 4, cy + 4);
            p.drawLine(cx + 4, cy, cx + 4, cy + 4);
            p.setPen(QPen(active_ ? QColor("#FFFFFF") : QColor("#E0E4EC"), 2.0f, Qt::SolidLine, Qt::FlatCap));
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
