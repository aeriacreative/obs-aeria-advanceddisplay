#include "canvas-settings-panel.hpp"
#include "style-constants.hpp"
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
    titleLabel_->setStyleSheet(kPanelTitleStylesheet);
    mainLayout->addWidget(titleLabel_);

    // Subtitle
    subTitleLabel_ = new QLabel("Settings for Canvas Utama", this);
    subTitleLabel_->setStyleSheet("font-family: 'Segoe UI', sans-serif; font-size: 10px; color: #9BA1AD; padding: 0 4px;");
    mainLayout->addWidget(subTitleLabel_);

    // Canvas Size Grid
    auto* sizeWidget = new QWidget(this);
    auto* sizeLayout = new QGridLayout(sizeWidget);
    sizeLayout->setContentsMargins(0, 0, 0, 0);
    sizeLayout->setSpacing(6);

    auto* lblSize = new QLabel("Canvas Size:", sizeWidget);
    lblSize->setStyleSheet("color: #D8DCE2; font-family: 'Segoe UI', sans-serif; font-size: 10px;");
    sizeLayout->addWidget(lblSize, 0, 0, 1, 2);

    sizePresetCombo_ = new QComboBox(sizeWidget);
    sizePresetCombo_->setStyleSheet(kComboBoxStylesheet);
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
    spinWidth_->setStyleSheet(kSpinBoxStylesheet);
    connect(spinWidth_, QOverload<int>::of(&QSpinBox::valueChanged), this, &CanvasSettingsPanel::OnCustomSizeChanged);
    sizeLayout->addWidget(spinWidth_, 2, 0);

    spinHeight_ = new QSpinBox(sizeWidget);
    spinHeight_->setRange(100, 16384);
    spinHeight_->setValue(1080);
    spinHeight_->setSuffix(" px H");
    spinHeight_->setStyleSheet(kSpinBoxStylesheet);
    connect(spinHeight_, QOverload<int>::of(&QSpinBox::valueChanged), this, &CanvasSettingsPanel::OnCustomSizeChanged);
    sizeLayout->addWidget(spinHeight_, 2, 1);

    mainLayout->addWidget(sizeWidget);

    // Projector Settings
    auto* lblProjector = new QLabel("Output Projector:", this);
    lblProjector->setStyleSheet("color: #D8DCE2; font-family: 'Segoe UI', sans-serif; font-size: 10px; margin-top: 6px;");
    mainLayout->addWidget(lblProjector);

    monitorCombo_ = new QComboBox(this);
    monitorCombo_->setStyleSheet(kComboBoxStylesheet);
    connect(monitorCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CanvasSettingsPanel::OnMonitorIndexChanged);
    mainLayout->addWidget(monitorCombo_);

    // Projector Action Buttons
    btnOutputProjector_ = new QPushButton("Start Output Projector", this);
    btnOutputProjector_->setCursor(Qt::PointingHandCursor);
    btnOutputProjector_->setFixedHeight(26);
    btnOutputProjector_->setStyleSheet(kButtonStylesheet);
    connect(btnOutputProjector_, &QPushButton::clicked, this, &CanvasSettingsPanel::OnToggleOutputProjector);
    mainLayout->addWidget(btnOutputProjector_);

    btnWindowProjector_ = new QPushButton("Start Window Projector", this);
    btnWindowProjector_->setCursor(Qt::PointingHandCursor);
    btnWindowProjector_->setFixedHeight(26);
    btnWindowProjector_->setStyleSheet(kButtonStylesheet);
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

    // Sync Projector Button States (OBS Yami native style)
    bool isOutputRunning = ProjectorManager::Instance().IsFullscreenProjectorActive(canvas->id);
    if (isOutputRunning) {
        btnOutputProjector_->setText("Stop Output Projector");
        btnOutputProjector_->setStyleSheet(kPrimaryButtonStylesheet);
    } else {
        btnOutputProjector_->setText("Start Output Projector");
        btnOutputProjector_->setStyleSheet(kButtonStylesheet);
    }

    bool isWindowRunning = ProjectorManager::Instance().IsWindowProjectorActive(canvas->id);
    if (isWindowRunning) {
        btnWindowProjector_->setText("Close Window Projector");
        btnWindowProjector_->setStyleSheet(kPrimaryButtonStylesheet);
    } else {
        btnWindowProjector_->setText("Start Window Projector");
        btnWindowProjector_->setStyleSheet(kButtonStylesheet);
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
