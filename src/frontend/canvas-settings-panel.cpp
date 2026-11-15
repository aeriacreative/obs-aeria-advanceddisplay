#include "canvas-settings-panel.hpp"
#include "core/display-model.hpp"
#include "render/projector-manager.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>

namespace AeriaDisplay {

CanvasSettingsPanel::CanvasSettingsPanel(QWidget* parent) : QWidget(parent) {
    SetupUI();
    RefreshPanel();

    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, &CanvasSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::CanvasListChanged, this, &CanvasSettingsPanel::RefreshPanel);
    connect(&ProjectorManager::Instance(), &ProjectorManager::ProjectorStateChanged, this, &CanvasSettingsPanel::RefreshPanel);
}

void CanvasSettingsPanel::SetupUI() {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 6, 6, 6);
    mainLayout->setSpacing(8);

    // Title Header
    titleLabel_ = new QLabel("Canvas Settings", this);
    titleLabel_->setStyleSheet("font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; color: #FFF; background: #181B24; padding: 4px 6px; border: 1px solid #363E52; border-radius: 2px;");
    mainLayout->addWidget(titleLabel_);

    // Subtitle
    subTitleLabel_ = new QLabel("Settings for Canvas Utama", this);
    subTitleLabel_->setStyleSheet("font-family: 'Segoe UI', sans-serif; font-size: 10px; color: #7C88A1; padding: 0 4px;");
    mainLayout->addWidget(subTitleLabel_);

    // Canvas Size Grid
    auto* sizeWidget = new QWidget(this);
    auto* sizeLayout = new QGridLayout(sizeWidget);
    sizeLayout->setContentsMargins(0, 0, 0, 0);
    sizeLayout->setSpacing(6);

    auto* lblSize = new QLabel("Canvas Size:", sizeWidget);
    lblSize->setStyleSheet("color: #E0E0E0; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold;");
    sizeLayout->addWidget(lblSize, 0, 0, 1, 2);

    sizePresetCombo_ = new QComboBox(sizeWidget);
    sizePresetCombo_->setStyleSheet("QComboBox { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 3px 6px; font-size: 10px; font-weight: bold; } QComboBox::drop-down { border: none; }");
    sizePresetCombo_->addItem("1920 x 1080 (FHD 16:9)", "1920x1080");
    sizePresetCombo_->addItem("1280 x 720 (HD 16:9)", "1280x720");
    sizePresetCombo_->addItem("2560 x 1440 (2K 16:9)", "2560x1440");
    sizePresetCombo_->addItem("3840 x 2160 (4K 16:9)", "3840x2160");
    sizePresetCombo_->addItem("3840 x 1080 (Dual 16:9)", "3840x1080");
    sizePresetCombo_->addItem("5760 x 1080 (Triple 16:9)", "5760x1080");
    sizePresetCombo_->addItem("Custom...", "custom");
    connect(sizePresetCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CanvasSettingsPanel::OnSizePresetChanged);
    sizeLayout->addWidget(sizePresetCombo_, 1, 0, 1, 2);

    spinWidth_ = new QSpinBox(sizeWidget);
    spinWidth_->setRange(100, 16384);
    spinWidth_->setValue(1920);
    spinWidth_->setSuffix(" px W");
    spinWidth_->setStyleSheet("QSpinBox { background: #1C202A; color: #00D2FF; border: 1px solid #363E52; border-radius: 2px; padding: 2px 4px; font-size: 10px; font-weight: bold; }");
    connect(spinWidth_, QOverload<int>::of(&QSpinBox::valueChanged), this, &CanvasSettingsPanel::OnCustomSizeChanged);
    sizeLayout->addWidget(spinWidth_, 2, 0);

    spinHeight_ = new QSpinBox(sizeWidget);
    spinHeight_->setRange(100, 16384);
    spinHeight_->setValue(1080);
    spinHeight_->setSuffix(" px H");
    spinHeight_->setStyleSheet("QSpinBox { background: #1C202A; color: #00D2FF; border: 1px solid #363E52; border-radius: 2px; padding: 2px 4px; font-size: 10px; font-weight: bold; }");
    connect(spinHeight_, QOverload<int>::of(&QSpinBox::valueChanged), this, &CanvasSettingsPanel::OnCustomSizeChanged);
    sizeLayout->addWidget(spinHeight_, 2, 1);

    mainLayout->addWidget(sizeWidget);

    // Projector Settings
    auto* lblProjector = new QLabel("Output Projector:", this);
    lblProjector->setStyleSheet("color: #E0E0E0; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold; margin-top: 6px;");
    mainLayout->addWidget(lblProjector);

    monitorCombo_ = new QComboBox(this);
    monitorCombo_->setStyleSheet("QComboBox { background: #1C202A; color: #00D2FF; border: 1px solid #363E52; border-radius: 2px; padding: 3px 6px; font-size: 10px; font-weight: bold; } QComboBox::drop-down { border: none; }");
    connect(monitorCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CanvasSettingsPanel::OnMonitorIndexChanged);
    mainLayout->addWidget(monitorCombo_);

    // Projector Action Buttons
    btnOutputProjector_ = new QPushButton("Start Output Projector", this);
    btnOutputProjector_->setCursor(Qt::PointingHandCursor);
    btnOutputProjector_->setFixedHeight(26);
    btnOutputProjector_->setStyleSheet(
        "QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold; }"
        "QPushButton:hover { background: #282E3C; border-color: #00D2FF; color: #00D2FF; }"
    );
    connect(btnOutputProjector_, &QPushButton::clicked, this, &CanvasSettingsPanel::OnToggleOutputProjector);
    mainLayout->addWidget(btnOutputProjector_);

    btnWindowProjector_ = new QPushButton("Start Window Projector", this);
    btnWindowProjector_->setCursor(Qt::PointingHandCursor);
    btnWindowProjector_->setFixedHeight(24);
    btnWindowProjector_->setStyleSheet(
        "QPushButton { background: #141720; color: #A0A0A0; border: 1px solid #282E3C; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 10px; }"
        "QPushButton:hover { background: #1C202A; color: #FFF; border-color: #363E52; }"
    );
    connect(btnWindowProjector_, &QPushButton::clicked, this, &CanvasSettingsPanel::OnToggleWindowProjector);
    mainLayout->addWidget(btnWindowProjector_);

    mainLayout->addStretch(1);
}

void CanvasSettingsPanel::RefreshPanel() {
    updating_ = true;
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) {
        updating_ = false;
        return;
    }

    subTitleLabel_->setText(QString("Settings for %1").arg(QString::fromStdString(canvas->name)));

    spinWidth_->setValue(canvas->width);
    spinHeight_->setValue(canvas->height);

    // Sync Preset
    QString currentSizeStr = QString("%1x%2").arg(canvas->width).arg(canvas->height);
    int presetIdx = sizePresetCombo_->findData(currentSizeStr);
    if (presetIdx >= 0) {
        sizePresetCombo_->setCurrentIndex(presetIdx);
    } else {
        int customIdx = sizePresetCombo_->findData("custom");
        if (customIdx >= 0) sizePresetCombo_->setCurrentIndex(customIdx);
    }

    // Populate Monitors
    monitorCombo_->clear();
    auto monitors = ProjectorManager::Instance().GetAvailableMonitors();
    int selectComboIdx = 0;
    for (size_t i = 0; i < monitors.size(); ++i) {
        const auto& m = monitors[i];
        monitorCombo_->addItem(QString::fromStdString(m.name), m.index);
        if (m.index == canvas->projector_monitor) {
            selectComboIdx = static_cast<int>(i);
        }
    }
    monitorCombo_->setCurrentIndex(selectComboIdx);

    // Sync Projector Button States
    bool isOutputRunning = ProjectorManager::Instance().IsFullscreenProjectorActive(canvas->id);
    if (isOutputRunning) {
        btnOutputProjector_->setText("Stop Output Projector");
        btnOutputProjector_->setStyleSheet(
            "QPushButton { background: #00E676; color: #000; border: 1px solid #00E676; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold; }"
            "QPushButton:hover { background: #00C853; color: #000; }"
        );
    } else {
        btnOutputProjector_->setText("Start Output Projector");
        btnOutputProjector_->setStyleSheet(
            "QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold; }"
            "QPushButton:hover { background: #282E3C; border-color: #00D2FF; color: #00D2FF; }"
        );
    }

    bool isWindowRunning = ProjectorManager::Instance().IsWindowProjectorActive(canvas->id);
    if (isWindowRunning) {
        btnWindowProjector_->setText("Close Window Projector");
        btnWindowProjector_->setStyleSheet(
            "QPushButton { background: #00D2FF; color: #000; border: 1px solid #00D2FF; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold; }"
            "QPushButton:hover { background: #00A6CC; }"
        );
    } else {
        btnWindowProjector_->setText("Start Window Projector");
        btnWindowProjector_->setStyleSheet(
            "QPushButton { background: #141720; color: #A0A0A0; border: 1px solid #282E3C; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 10px; }"
            "QPushButton:hover { background: #1C202A; color: #FFF; border-color: #363E52; }"
        );
    }

    updating_ = false;
}

void CanvasSettingsPanel::OnMonitorIndexChanged(int comboIdx) {
    if (updating_) return;
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    int monIndex = monitorCombo_->itemData(comboIdx).toInt();
    DisplayModel::Instance().SetCanvasProjectorMonitor(canvas->id, monIndex);
}

void CanvasSettingsPanel::OnSizePresetChanged(int index) {
    if (updating_) return;
    QString val = sizePresetCombo_->itemData(index).toString();
    if (val != "custom") {
        QStringList parts = val.split('x');
        if (parts.size() == 2) {
            uint32_t w = parts[0].toUInt();
            uint32_t h = parts[1].toUInt();
            auto* canvas = DisplayModel::Instance().GetActiveCanvas();
            if (canvas) {
                DisplayModel::Instance().SetCanvasSize(canvas->id, w, h);
                RefreshPanel();
            }
        }
    }
}

void CanvasSettingsPanel::OnCustomSizeChanged() {
    if (updating_) return;
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    uint32_t w = static_cast<uint32_t>(spinWidth_->value());
    uint32_t h = static_cast<uint32_t>(spinHeight_->value());
    DisplayModel::Instance().SetCanvasSize(canvas->id, w, h);
}

void CanvasSettingsPanel::OnToggleOutputProjector() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    if (ProjectorManager::Instance().IsFullscreenProjectorActive(canvas->id)) {
        ProjectorManager::Instance().StopFullscreenProjector(canvas->id);
    } else {
        ProjectorManager::Instance().StartFullscreenProjector(canvas->id);
    }
    RefreshPanel();
}

void CanvasSettingsPanel::OnToggleWindowProjector() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    if (ProjectorManager::Instance().IsWindowProjectorActive(canvas->id)) {
        ProjectorManager::Instance().StopWindowProjector(canvas->id);
    } else {
        ProjectorManager::Instance().StartWindowProjector(canvas->id);
    }
    RefreshPanel();
}

} // namespace AeriaDisplay
