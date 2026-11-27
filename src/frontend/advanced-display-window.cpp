#include "advanced-display-window.hpp"
#include "core/display-model.hpp"
#include "core/display-serializer.hpp"
#include "render/video-feed-capture.hpp"
#include "render/projector-manager.hpp"
#include "style-constants.hpp"
#include "plugin-macros.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QSplitter>
#include <QFileDialog>
#include <QMessageBox>
#include <QCloseEvent>
#include <QMenu>
#include <obs-module.h>
#include <unordered_set>

namespace AeriaDisplay {

AdvancedDisplayWindow::AdvancedDisplayWindow(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(QString("Advanced Display v%1").arg(PLUGIN_VERSION));
    setWindowFlags(Qt::Window | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
    setSizeGripEnabled(true);
    setMinimumSize(850, 520);
    resize(1240, 780);
    setStyleSheet("background: #121418; color: #FFFFFF; font-family: 'Segoe UI', sans-serif;");

    SetupUI();
    UpdateTabAndModeUI();

    connect(&DisplayModel::Instance(), &DisplayModel::TabChanged, this, [this](CanvasViewTab) {
        UpdateTabAndModeUI();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::EditModeChanged, this, [this](OutputEditMode) {
        UpdateTabAndModeUI();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::UndoRedoStateChanged, this, [this]() {
        btnUndo_->setEnabled(DisplayModel::Instance().CanUndo());
        btnRedo_->setEnabled(DisplayModel::Instance().CanRedo());
    });
    connect(viewport_, &InteractiveViewport::ZoomChanged, this, [this](float z) {
        lblZoom_->setText(QString("%1%").arg(static_cast<int>(z * 100)));
    });
    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, [this](const std::string&) {
        if (isVisible()) SyncActiveSources();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SourceListChanged, this, [this]() {
        if (isVisible()) SyncActiveSources();
    });
}

void AdvancedDisplayWindow::ShowEditor() {
    backup_config_json_ = DisplaySerializer::SaveToJsonString(DisplayModel::Instance().GetConfig());
    show();
    raise();
    activateWindow();
    SyncActiveSources();
    viewport_->ZoomFit();
}

namespace {
    void CollectActiveNamesFromCanvas(const std::string& canvasId,
                                      std::vector<std::string>& outNames,
                                      std::unordered_set<std::string>& visited) {
        if (visited.count(canvasId)) return;
        visited.insert(canvasId);

        VirtualCanvas canvasCopy;
        if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvasCopy)) return;

        for (const auto& s : canvasCopy.sources) {
            if (IsFrameType(s.type) || s.target_name.empty()) continue;
            if (s.type == SourceType::Scene || s.type == SourceType::ObsSource) {
                outNames.push_back(s.target_name);
            } else if (s.type == SourceType::Canvas) {
                CollectActiveNamesFromCanvas(s.target_name, outNames, visited);
            }
        }
    }
}

void AdvancedDisplayWindow::SyncActiveSources() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) {
        VideoFeedCapture::Instance().ReleaseAllActiveSources();
        return;
    }
    std::vector<std::string> names;
    std::unordered_set<std::string> visited;
    CollectActiveNamesFromCanvas(canvas->id, names, visited);
    VideoFeedCapture::Instance().SyncActiveSources(names);
}

void AdvancedDisplayWindow::SetupUI() {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(8, 8, 8, 4);
    rootLayout->setSpacing(6);

    // ─── Main 3-Column Splitter ──────────────────────────────────────────────
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setHandleWidth(6);
    splitter->setStyleSheet("QSplitter::handle { background: #282E3C; } QSplitter::handle:hover { background: #00D2FF; }");

    // ─── 1. Left Column (Virtual Canvas & Canvas Sources - Resizable Vertical Splitter) ────
    auto* leftSplitter = new QSplitter(Qt::Vertical, splitter);
    leftSplitter->setHandleWidth(6);
    leftSplitter->setStyleSheet("QSplitter::handle { background: #282E3C; } QSplitter::handle:hover { background: #00D2FF; }");
    leftSplitter->setMinimumWidth(180);

    canvasList_ = new CanvasListWidget(leftSplitter);
    sourcesList_ = new SourcesListWidget(leftSplitter);

    leftSplitter->addWidget(canvasList_);
    leftSplitter->addWidget(sourcesList_);
    leftSplitter->setStretchFactor(0, 4);
    leftSplitter->setStretchFactor(1, 6);

    splitter->addWidget(leftSplitter);

    // ─── 2. Center Column (Tabs, Viewport, Toolbar, Credit) ───────────────────
    auto* centerCol = new QWidget(splitter);
    auto* centerLayout = new QVBoxLayout(centerCol);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(4);

    // Top Center Bar: [ Canvas Input ] | [ Canvas Output ] and Mode Buttons
    auto* topCenterBar = new QWidget(centerCol);
    topCenterBar->setFixedHeight(32);
    auto* topCenterLayout = new QHBoxLayout(topCenterBar);
    topCenterLayout->setContentsMargins(0, 0, 0, 0);
    topCenterLayout->setSpacing(4);

    btnTabInput_ = new QPushButton("Canvas Input", topCenterBar);
    btnTabInput_->setCheckable(true);
    btnTabInput_->setCursor(Qt::PointingHandCursor);
    btnTabInput_->setMinimumWidth(110);
    btnTabInput_->setFixedHeight(28);
    connect(btnTabInput_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnTabInputClicked);
    topCenterLayout->addWidget(btnTabInput_);

    btnTabOutput_ = new QPushButton("Canvas Output", topCenterBar);
    btnTabOutput_->setCheckable(true);
    btnTabOutput_->setCursor(Qt::PointingHandCursor);
    btnTabOutput_->setMinimumWidth(110);
    btnTabOutput_->setFixedHeight(28);
    connect(btnTabOutput_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnTabOutputClicked);
    topCenterLayout->addWidget(btnTabOutput_);

    topCenterLayout->addStretch(1);

    // Right-aligned mode buttons in Canvas Output mode
    btnModeEditPoint_ = new QPushButton("Edit point", topCenterBar);
    btnModeEditPoint_->setCheckable(true);
    btnModeEditPoint_->setCursor(Qt::PointingHandCursor);
    btnModeEditPoint_->setFixedHeight(24);
    btnModeEditPoint_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 2px 10px; font-size: 10px; font-weight: bold; } QPushButton:checked { background: #00D2FF; color: #000; }");
    connect(btnModeEditPoint_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnEditPointClicked);
    topCenterLayout->addWidget(btnModeEditPoint_);

    btnModeTransform_ = new QPushButton("Transform", topCenterBar);
    btnModeTransform_->setCheckable(true);
    btnModeTransform_->setCursor(Qt::PointingHandCursor);
    btnModeTransform_->setFixedHeight(24);
    btnModeTransform_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 2px 10px; font-size: 10px; font-weight: bold; } QPushButton:checked { background: #00D2FF; color: #000; }");
    connect(btnModeTransform_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnTransformClicked);
    topCenterLayout->addWidget(btnModeTransform_);

    centerLayout->addWidget(topCenterBar);

    // Viewport
    viewport_ = new InteractiveViewport(centerCol);
    viewport_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    centerLayout->addWidget(viewport_, 1);

    // Bottom Action Bar
    auto* bottomToolBar = new QWidget(centerCol);
    bottomToolBar->setFixedHeight(32);
    auto* bottomToolLayout = new QHBoxLayout(bottomToolBar);
    bottomToolLayout->setContentsMargins(0, 0, 0, 0);
    bottomToolLayout->setSpacing(6);

    // Zoom controls: [-] [ 33% ] [+]
    btnZoomOut_ = new QPushButton("−", bottomToolBar);
    btnZoomOut_->setFixedSize(24, 24);
    btnZoomOut_->setCursor(Qt::PointingHandCursor);
    btnZoomOut_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; font-weight: bold; } QPushButton:hover { background: #282E3C; }");
    connect(btnZoomOut_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnZoomOut);
    bottomToolLayout->addWidget(btnZoomOut_);

    lblZoom_ = new QLabel("100%", bottomToolBar);
    lblZoom_->setFixedWidth(42);
    lblZoom_->setAlignment(Qt::AlignCenter);
    lblZoom_->setStyleSheet("background: #181B24; color: #00D2FF; border: 1px solid #363E52; border-radius: 2px; font-size: 10px; font-weight: bold; padding: 2px;");
    bottomToolLayout->addWidget(lblZoom_);

    btnZoomIn_ = new QPushButton("+", bottomToolBar);
    btnZoomIn_->setFixedSize(24, 24);
    btnZoomIn_->setCursor(Qt::PointingHandCursor);
    btnZoomIn_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; font-weight: bold; } QPushButton:hover { background: #282E3C; }");
    connect(btnZoomIn_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnZoomIn);
    bottomToolLayout->addWidget(btnZoomIn_);

    comboScalePreset_ = new QComboBox(bottomToolBar);
    comboScalePreset_->setStyleSheet("QComboBox { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 2px 6px; font-size: 10px; }");
    comboScalePreset_->addItem("Scaled (Fit)", "fit");
    comboScalePreset_->addItem("50%", "50%");
    comboScalePreset_->addItem("100%", "100%");
    comboScalePreset_->addItem("200%", "200%");
    connect(comboScalePreset_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AdvancedDisplayWindow::OnScalePresetChanged);
    bottomToolLayout->addWidget(comboScalePreset_);

    // Snap, Hand, Undo, Redo, Config
    btnSnap_ = new MiniIconButton(MiniIconButton::IconType::Snap, bottomToolBar);
    btnSnap_->setToolTip("Toggle Snapping");
    btnSnap_->SetActive(DisplayModel::Instance().IsSnappingEnabled());
    connect(btnSnap_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnToggleSnap);
    bottomToolLayout->addWidget(btnSnap_);

    btnHand_ = new MiniIconButton(MiniIconButton::IconType::Hand, bottomToolBar);
    btnHand_->setToolTip("Hand Tool — Pan Canvas (Shortcut: Hold Space + Drag)");
    connect(btnHand_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnToggleHandTool);
    bottomToolLayout->addWidget(btnHand_);

    btnUndo_ = new MiniIconButton(MiniIconButton::IconType::Undo, bottomToolBar);
    btnUndo_->setToolTip("Undo");
    connect(btnUndo_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnUndo);
    bottomToolLayout->addWidget(btnUndo_);

    btnRedo_ = new MiniIconButton(MiniIconButton::IconType::Redo, bottomToolBar);
    btnRedo_->setToolTip("Redo");
    connect(btnRedo_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnRedo);
    bottomToolLayout->addWidget(btnRedo_);

    btnConfig_ = new MiniIconButton(MiniIconButton::IconType::Menu, bottomToolBar);
    btnConfig_->setToolTip("Export / Import Config");
    connect(btnConfig_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnConfigMenu);
    bottomToolLayout->addWidget(btnConfig_);

    bottomToolLayout->addStretch(1);

    // Cancel & Save & Close
    btnCancel_ = new QPushButton("Cancel", bottomToolBar);
    btnCancel_->setCursor(Qt::PointingHandCursor);
    btnCancel_->setFixedHeight(24);
    btnCancel_->setStyleSheet("QPushButton { background: #1C202A; color: #A0A0A0; border: 1px solid #363E52; border-radius: 3px; padding: 2px 14px; font-size: 10px; } QPushButton:hover { background: #282E3C; color: #FFF; }");
    connect(btnCancel_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnCancel);
    bottomToolLayout->addWidget(btnCancel_);

    btnSaveClose_ = new QPushButton("Save & Close", bottomToolBar);
    btnSaveClose_->setCursor(Qt::PointingHandCursor);
    btnSaveClose_->setFixedHeight(24);
    btnSaveClose_->setStyleSheet(
        "QPushButton { background: #00D2FF; color: #000; border: 1px solid #00D2FF; border-radius: 3px; padding: 2px 16px; font-size: 10px; font-weight: bold; }"
        "QPushButton:hover { background: #00E5FF; }"
    );
    connect(btnSaveClose_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnSaveAndClose);
    bottomToolLayout->addWidget(btnSaveClose_);

    centerLayout->addWidget(bottomToolBar);

    // Clickable Credit Link at the very bottom center
    auto* creditLabel = new QLabel(
        "<a href='https://github.com/aeriacreative' style='color:#555F73; text-decoration:none; font-size:10px; font-weight:bold;'>"
        "Aeria Advanced Display (github.com/aeriacreative)</a>",
        centerCol
    );
    creditLabel->setTextFormat(Qt::RichText);
    creditLabel->setOpenExternalLinks(true);
    creditLabel->setAlignment(Qt::AlignCenter);
    centerLayout->addWidget(creditLabel);

    splitter->addWidget(centerCol);

    // ─── 3. Right Column (Canvas Settings & Sources Settings - Resizable Vertical Splitter) ────
    auto* rightSplitter = new QSplitter(Qt::Vertical, splitter);
    rightSplitter->setHandleWidth(6);
    rightSplitter->setStyleSheet("QSplitter::handle { background: #282E3C; } QSplitter::handle:hover { background: #00D2FF; }");
    rightSplitter->setMinimumWidth(200);

    canvasSettings_ = new CanvasSettingsPanel(rightSplitter);
    sourcesSettings_ = new SourcesSettingsPanel(rightSplitter);

    rightSplitter->addWidget(canvasSettings_);
    rightSplitter->addWidget(sourcesSettings_);
    rightSplitter->setStretchFactor(0, 4);
    rightSplitter->setStretchFactor(1, 6);

    splitter->addWidget(rightSplitter);

    // Initial Splitter Proportions
    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 6);
    splitter->setStretchFactor(2, 2);

    rootLayout->addWidget(splitter);
}

void AdvancedDisplayWindow::UpdateTabAndModeUI() {
    CanvasViewTab tab = DisplayModel::Instance().GetActiveTab();
    OutputEditMode mode = DisplayModel::Instance().GetEditMode();

    if (tab == CanvasViewTab::Input) {
        btnTabInput_->setChecked(true);
        btnTabInput_->setStyleSheet("QPushButton { background: #00D2FF; color: #000; border: 1px solid #00D2FF; border-radius: 2px; font-weight: bold; font-size: 11px; }");
        btnTabOutput_->setChecked(false);
        btnTabOutput_->setStyleSheet("QPushButton { background: #1C202A; color: #A0A0A0; border: 1px solid #363E52; border-radius: 2px; font-weight: bold; font-size: 11px; }");

        btnModeEditPoint_->setVisible(false);
        btnModeTransform_->setVisible(false);
    } else {
        btnTabInput_->setChecked(false);
        btnTabInput_->setStyleSheet("QPushButton { background: #1C202A; color: #A0A0A0; border: 1px solid #363E52; border-radius: 2px; font-weight: bold; font-size: 11px; }");
        btnTabOutput_->setChecked(true);
        btnTabOutput_->setStyleSheet("QPushButton { background: #00D2FF; color: #000; border: 1px solid #00D2FF; border-radius: 2px; font-weight: bold; font-size: 11px; }");

        btnModeEditPoint_->setVisible(true);
        btnModeTransform_->setVisible(true);

        btnModeEditPoint_->setChecked(mode == OutputEditMode::EditPoint);
        btnModeTransform_->setChecked(mode == OutputEditMode::Transform);
    }
}

void AdvancedDisplayWindow::OnTabInputClicked() {
    DisplayModel::Instance().SetActiveTab(CanvasViewTab::Input);
}

void AdvancedDisplayWindow::OnTabOutputClicked() {
    DisplayModel::Instance().SetActiveTab(CanvasViewTab::Output);
}

void AdvancedDisplayWindow::OnEditPointClicked() {
    DisplayModel::Instance().SetEditMode(OutputEditMode::EditPoint);
}

void AdvancedDisplayWindow::OnTransformClicked() {
    DisplayModel::Instance().SetEditMode(OutputEditMode::Transform);
}

void AdvancedDisplayWindow::OnZoomIn() {
    viewport_->SetZoom(viewport_->GetZoom() * 1.25f);
}

void AdvancedDisplayWindow::OnZoomOut() {
    viewport_->SetZoom(viewport_->GetZoom() / 1.25f);
}

void AdvancedDisplayWindow::OnScalePresetChanged(int index) {
    QString val = comboScalePreset_->itemData(index).toString();
    viewport_->SetPresetScale(val);
}

void AdvancedDisplayWindow::OnToggleSnap() {
    bool snap = !DisplayModel::Instance().IsSnappingEnabled();
    DisplayModel::Instance().SetSnappingEnabled(snap);
    btnSnap_->SetActive(snap);
}

void AdvancedDisplayWindow::OnToggleHandTool() {
    bool active = !viewport_->IsHandToolActive();
    viewport_->SetHandToolActive(active);
    btnHand_->SetActive(active);
}

void AdvancedDisplayWindow::OnUndo() {
    DisplayModel::Instance().Undo();
}

void AdvancedDisplayWindow::OnRedo() {
    DisplayModel::Instance().Redo();
}

void AdvancedDisplayWindow::OnConfigMenu() {
    QMenu menu(this);
    menu.setStyleSheet(kMenuStylesheet);

    menu.addAction("Export Config...", this, &AdvancedDisplayWindow::OnExportConfig);
    menu.addAction("Import Config...", this, &AdvancedDisplayWindow::OnImportConfig);

    menu.exec(btnConfig_->mapToGlobal(QPoint(0, btnConfig_->height())));
}

void AdvancedDisplayWindow::OnExportConfig() {
    QString path = QFileDialog::getSaveFileName(this, "Export Advanced Display Config",
                                              "advanced_display_config.json",
                                              "JSON Files (*.json);;All Files (*)");
    if (!path.isEmpty()) {
        if (DisplaySerializer::ExportToFile(DisplayModel::Instance().GetConfig(), path.toStdString())) {
            QMessageBox::information(this, "Export Config", "Config successfully exported!");
        } else {
            QMessageBox::critical(this, "Export Config", "Failed to export config file.");
        }
    }
}

void AdvancedDisplayWindow::OnImportConfig() {
    QString path = QFileDialog::getOpenFileName(this, "Import Advanced Display Config",
                                              "",
                                              "JSON Files (*.json);;All Files (*)");
    if (!path.isEmpty()) {
        DisplayConfig imported;
        if (DisplaySerializer::ImportFromFile(imported, path.toStdString())) {
            DisplayModel::Instance().LoadFromConfig(imported);
            QMessageBox::information(this, "Import Config", "Config successfully imported!");
        } else {
            QMessageBox::critical(this, "Import Config", "Failed to load config file.");
        }
    }
}

void AdvancedDisplayWindow::OnSaveAndClose() {
    // Save to plugin configuration file in OBS user data
    char* path = obs_module_config_path("config.json");
    if (path) {
        std::string configFile = path;
        bfree(path);
        DisplaySerializer::ExportToFile(DisplayModel::Instance().GetConfig(), configFile);
    }

    // Projectors manage their own active source refs in CanvasSourceObs
    VideoFeedCapture::Instance().ReleaseAllActiveSources();
    accept();
}

void AdvancedDisplayWindow::OnCancel() {
    if (!backup_config_json_.empty()) {
        DisplayConfig original;
        if (DisplaySerializer::LoadFromJsonString(original, backup_config_json_)) {
            DisplayModel::Instance().LoadFromConfig(original);
        }
    }

    VideoFeedCapture::Instance().ReleaseAllActiveSources();
    reject();
}

void AdvancedDisplayWindow::closeEvent(QCloseEvent* event) {
    VideoFeedCapture::Instance().ReleaseAllActiveSources();
    event->accept();
}

} // namespace AeriaDisplay
