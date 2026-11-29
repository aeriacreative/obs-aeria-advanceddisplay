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
#include <QHideEvent>
#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QAbstractSpinBox>
#include <QTimer>
#include <QMenu>
#include <obs-module.h>
#include <unordered_set>

namespace AeriaDisplay {

AdvancedDisplayWindow::AdvancedDisplayWindow(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(QString("%1 v%2").arg(obs_module_text("AdvancedDisplay")).arg(PLUGIN_VERSION));
    setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
    setSizeGripEnabled(true);
    setMinimumSize(920, 560);
    resize(1240, 780);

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
    connect(&DisplayModel::Instance(), &DisplayModel::ConfigChanged, this, [this]() {
        btnSnap_->SetActive(DisplayModel::Instance().IsSnappingEnabled());
        btnUndo_->setEnabled(DisplayModel::Instance().CanUndo());
        btnRedo_->setEnabled(DisplayModel::Instance().CanRedo());
        UpdateTabAndModeUI();
        if (isVisible()) SyncActiveSources();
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
    btnSnap_->SetActive(DisplayModel::Instance().IsSnappingEnabled());
    btnUndo_->setEnabled(DisplayModel::Instance().CanUndo());
    btnRedo_->setEnabled(DisplayModel::Instance().CanRedo());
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
    splitter->setHandleWidth(5);

    // ─── 1. Left Column (Virtual Canvas & Canvas Sources - Resizable Vertical Splitter) ────
    auto* leftSplitter = new QSplitter(Qt::Vertical, splitter);
    leftSplitter->setHandleWidth(5);
    leftSplitter->setChildrenCollapsible(false);
    leftSplitter->setMinimumWidth(210);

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
    topCenterBar->setFixedHeight(30);
    auto* topCenterLayout = new QHBoxLayout(topCenterBar);
    topCenterLayout->setContentsMargins(0, 1, 0, 1);
    topCenterLayout->setSpacing(6);

    btnTabInput_ = new QPushButton(obs_module_text("CanvasInput"), topCenterBar);
    btnTabInput_->setCheckable(true);
    btnTabInput_->setCursor(Qt::PointingHandCursor);
    btnTabInput_->setMinimumWidth(110);
    btnTabInput_->setFixedHeight(26);
    connect(btnTabInput_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnTabInputClicked);
    topCenterLayout->addWidget(btnTabInput_);

    btnTabOutput_ = new QPushButton(obs_module_text("CanvasOutput"), topCenterBar);
    btnTabOutput_->setCheckable(true);
    btnTabOutput_->setCursor(Qt::PointingHandCursor);
    btnTabOutput_->setMinimumWidth(110);
    btnTabOutput_->setFixedHeight(26);
    connect(btnTabOutput_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnTabOutputClicked);
    topCenterLayout->addWidget(btnTabOutput_);

    topCenterLayout->addStretch(1);

    // Right-aligned mode buttons in Canvas Output mode
    btnModeEditPoint_ = new QPushButton(obs_module_text("EditPoint"), topCenterBar);
    btnModeEditPoint_->setCheckable(true);
    btnModeEditPoint_->setCursor(Qt::PointingHandCursor);
    btnModeEditPoint_->setFixedHeight(26);
    connect(btnModeEditPoint_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnEditPointClicked);
    topCenterLayout->addWidget(btnModeEditPoint_);

    btnModeTransform_ = new QPushButton(obs_module_text("Transform"), topCenterBar);
    btnModeTransform_->setCheckable(true);
    btnModeTransform_->setCursor(Qt::PointingHandCursor);
    btnModeTransform_->setFixedHeight(26);
    connect(btnModeTransform_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnTransformClicked);
    topCenterLayout->addWidget(btnModeTransform_);

    centerLayout->addWidget(topCenterBar);

    // Viewport
    viewport_ = new InteractiveViewport(centerCol);
    viewport_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    centerLayout->addWidget(viewport_, 1);

    // Bottom Action Bar
    auto* bottomToolBar = new QWidget(centerCol);
    bottomToolBar->setFixedHeight(30);
    auto* bottomToolLayout = new QHBoxLayout(bottomToolBar);
    bottomToolLayout->setContentsMargins(0, 1, 0, 1);
    bottomToolLayout->setSpacing(6);

    // Zoom controls: [-] [ 33% ] [+]
    btnZoomOut_ = new MiniIconButton(MiniIconButton::IconType::ZoomOut, bottomToolBar);
    btnZoomOut_->setToolTip("Zoom Out");
    connect(btnZoomOut_, &QAbstractButton::clicked, this, &AdvancedDisplayWindow::OnZoomOut);
    bottomToolLayout->addWidget(btnZoomOut_);

    lblZoom_ = new QLabel("100%", bottomToolBar);
    lblZoom_->setFixedSize(48, 26);
    lblZoom_->setAlignment(Qt::AlignCenter);
    lblZoom_->setFrameShape(QFrame::StyledPanel);
    QFont zf = lblZoom_->font();
    zf.setBold(true);
    lblZoom_->setFont(zf);
    bottomToolLayout->addWidget(lblZoom_);

    btnZoomIn_ = new MiniIconButton(MiniIconButton::IconType::ZoomIn, bottomToolBar);
    btnZoomIn_->setToolTip("Zoom In");
    connect(btnZoomIn_, &QAbstractButton::clicked, this, &AdvancedDisplayWindow::OnZoomIn);
    bottomToolLayout->addWidget(btnZoomIn_);

    comboScalePreset_ = new QComboBox(bottomToolBar);
    comboScalePreset_->setFixedHeight(26);
    comboScalePreset_->addItem("Scale to Window", "fit");
    comboScalePreset_->addItem("50%", "50%");
    comboScalePreset_->addItem("100%", "100%");
    comboScalePreset_->addItem("200%", "200%");
    connect(comboScalePreset_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AdvancedDisplayWindow::OnScalePresetChanged);
    bottomToolLayout->addWidget(comboScalePreset_);

    // Snap, Hand, Undo, Redo, Config
    btnSnap_ = new MiniIconButton(MiniIconButton::IconType::Snap, bottomToolBar);
    btnSnap_->setToolTip("Toggle Snapping (Hold Ctrl while dragging to disable temporarily)");
    btnSnap_->SetActive(DisplayModel::Instance().IsSnappingEnabled());
    connect(btnSnap_, &QAbstractButton::clicked, this, &AdvancedDisplayWindow::OnToggleSnap);
    bottomToolLayout->addWidget(btnSnap_);

    btnHand_ = new MiniIconButton(MiniIconButton::IconType::Hand, bottomToolBar);
    btnHand_->setToolTip("Hand Tool — Pan Canvas (Shortcut: Hold Space + Drag)");
    connect(btnHand_, &QAbstractButton::clicked, this, &AdvancedDisplayWindow::OnToggleHandTool);
    bottomToolLayout->addWidget(btnHand_);

    btnUndo_ = new MiniIconButton(MiniIconButton::IconType::Undo, bottomToolBar);
    btnUndo_->setToolTip("Undo");
    connect(btnUndo_, &QAbstractButton::clicked, this, &AdvancedDisplayWindow::OnUndo);
    bottomToolLayout->addWidget(btnUndo_);

    btnRedo_ = new MiniIconButton(MiniIconButton::IconType::Redo, bottomToolBar);
    btnRedo_->setToolTip("Redo");
    connect(btnRedo_, &QAbstractButton::clicked, this, &AdvancedDisplayWindow::OnRedo);
    bottomToolLayout->addWidget(btnRedo_);

    btnConfig_ = new MiniIconButton(MiniIconButton::IconType::Menu, bottomToolBar);
    btnConfig_->setToolTip(obs_module_text("ConfigButtonTooltip"));
    connect(btnConfig_, &QAbstractButton::clicked, this, &AdvancedDisplayWindow::OnConfigMenu);
    bottomToolLayout->addWidget(btnConfig_);

    bottomToolLayout->addStretch(1);

    // Cancel & Save & Close
    btnCancel_ = new QPushButton(obs_module_text("Cancel"), bottomToolBar);
    btnCancel_->setCursor(Qt::PointingHandCursor);
    btnCancel_->setFixedHeight(26);
    connect(btnCancel_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnCancel);
    bottomToolLayout->addWidget(btnCancel_);

    btnSaveClose_ = new QPushButton(obs_module_text("SaveAndClose"), bottomToolBar);
    btnSaveClose_->setCursor(Qt::PointingHandCursor);
    btnSaveClose_->setFixedHeight(26);
    btnSaveClose_->setProperty("class", "button-primary");
    RepolishWidget(btnSaveClose_);
    connect(btnSaveClose_, &QPushButton::clicked, this, &AdvancedDisplayWindow::OnSaveAndClose);
    bottomToolLayout->addWidget(btnSaveClose_);

    centerLayout->addWidget(bottomToolBar);

    // Clickable credit link at the very bottom center: plain thin white text.
    auto* creditLabel = new QLabel(
        "<a href='https://github.com/aeriacreative' style='text-decoration:none; color:#FFFFFF;'>"
        "Aeria Advanced Display (github.com/aeriacreative)</a>",
        centerCol
    );
    creditLabel->setTextFormat(Qt::RichText);
    creditLabel->setOpenExternalLinks(true);
    creditLabel->setAlignment(Qt::AlignCenter);
    creditLabel->setCursor(Qt::PointingHandCursor);
    creditLabel->setToolTip("Open github.com/aeriacreative");
    QFont cf = creditLabel->font();
    cf.setPointSize(8);
    cf.setBold(false);
    creditLabel->setFont(cf);
    creditLabel->setStyleSheet("background: transparent; color: #FFFFFF;");
    centerLayout->addWidget(creditLabel);

    splitter->addWidget(centerCol);

    // ─── 3. Right Column (Locked Canvas Settings + Scrollable Sources Settings) ───
    auto* rightCol = new QWidget(splitter);
    rightCol->setMinimumWidth(260);
    auto* rightLayout = new QVBoxLayout(rightCol);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(4);

    canvasSettings_ = new CanvasSettingsPanel(rightCol);
    canvasSettings_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    sourcesSettings_ = new SourcesSettingsPanel(rightCol);

    rightLayout->addWidget(canvasSettings_, 0);
    rightLayout->addWidget(sourcesSettings_, 1);

    splitter->addWidget(rightCol);

    // Initial Splitter Proportions
    splitter->setChildrenCollapsible(false);
    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 6);
    splitter->setStretchFactor(2, 2);
    splitter->setSizes({230, 740, 270});

    rootLayout->addWidget(splitter);
}

void AdvancedDisplayWindow::UpdateTabAndModeUI() {
    CanvasViewTab tab = DisplayModel::Instance().GetActiveTab();
    OutputEditMode mode = DisplayModel::Instance().GetEditMode();

    if (tab == CanvasViewTab::Input) {
        btnTabInput_->setChecked(true);
        btnTabOutput_->setChecked(false);

        btnModeEditPoint_->setVisible(false);
        btnModeTransform_->setVisible(false);
    } else {
        btnTabInput_->setChecked(false);
        btnTabOutput_->setChecked(true);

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
    // Preserve zoom/pan — Undo emits ActiveCanvasChanged which triggers ZoomFit().
    // Defer restore via QTimer::singleShot(0) so all synchronous signals finish first.
    float savedZoom = viewport_->GetZoom();
    QPointF savedPan = viewport_->GetPanOffset();
    DisplayModel::Instance().Undo();
    QTimer::singleShot(0, viewport_, [vp = viewport_, z = savedZoom, p = savedPan]() {
        vp->SetZoom(z);
        vp->SetPanOffset(p);
        vp->update();
    });
}

void AdvancedDisplayWindow::OnRedo() {
    // Preserve zoom/pan — deferred to avoid blank flash from ZoomFit() signal.
    float savedZoom = viewport_->GetZoom();
    QPointF savedPan = viewport_->GetPanOffset();
    DisplayModel::Instance().Redo();
    QTimer::singleShot(0, viewport_, [vp = viewport_, z = savedZoom, p = savedPan]() {
        vp->SetZoom(z);
        vp->SetPanOffset(p);
        vp->update();
    });
}

void AdvancedDisplayWindow::OnConfigMenu() {
    QMenu menu(this);

    menu.addAction(obs_module_text("ExportConfigMenu"), this, &AdvancedDisplayWindow::OnExportConfig);
    menu.addAction(obs_module_text("ImportConfigMenu"), this, &AdvancedDisplayWindow::OnImportConfig);

    menu.exec(btnConfig_->mapToGlobal(QPoint(0, btnConfig_->height())));
}

void AdvancedDisplayWindow::OnExportConfig() {
    QString path = QFileDialog::getSaveFileName(this, obs_module_text("ExportConfigDialog"),
                                              "advanced_display_config.json",
                                              "JSON Files (*.json);;All Files (*)");
    if (!path.isEmpty()) {
        if (DisplaySerializer::ExportToFile(DisplayModel::Instance().GetConfig(), path.toStdString())) {
            QMessageBox::information(this, obs_module_text("ExportConfigTitle"), obs_module_text("ConfigExported"));
        } else {
            QMessageBox::critical(this, obs_module_text("ExportConfigTitle"), obs_module_text("ConfigExportFailed"));
        }
    }
}

void AdvancedDisplayWindow::OnImportConfig() {
    QString path = QFileDialog::getOpenFileName(this, obs_module_text("ImportConfigDialog"),
                                              "",
                                              "JSON Files (*.json);;All Files (*)");
    if (!path.isEmpty()) {
        DisplayConfig imported;
        if (DisplaySerializer::ImportFromFile(imported, path.toStdString())) {
            DisplayModel::Instance().LoadFromConfig(imported);
            QMessageBox::information(this, obs_module_text("ImportConfigTitle"), obs_module_text("ConfigImported"));
        } else {
            QMessageBox::critical(this, obs_module_text("ImportConfigTitle"), obs_module_text("ConfigImportFailed"));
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

    // T8: OBS may have persisted a mid-edit config through its save callback while
    // the editor was open, so Cancel would not fully revert on disk. Persist the
    // restored model here so the saved config matches what the user sees.
    char* path = obs_module_config_path("config.json");
    if (path) {
        std::string configFile = path;
        bfree(path);
        DisplaySerializer::ExportToFile(DisplayModel::Instance().GetConfig(), configFile);
    }

    VideoFeedCapture::Instance().ReleaseAllActiveSources();
    reject();
}

bool AdvancedDisplayWindow::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        const int key = ke->key();
        const Qt::KeyboardModifiers mods = ke->modifiers();
        const bool ctrl = (mods & Qt::ControlModifier) != 0;
        QWidget* fw = focusWidget();
        bool inLineEdit = (qobject_cast<QLineEdit*>(fw) != nullptr &&
                           qobject_cast<QAbstractSpinBox*>(fw ? fw->parentWidget() : nullptr) == nullptr);
        bool inSpinBox = (qobject_cast<QAbstractSpinBox*>(fw) != nullptr ||
                          (fw && qobject_cast<QAbstractSpinBox*>(fw->parentWidget()) != nullptr));

        if (ctrl && (key == Qt::Key_Z || key == Qt::Key_Y) && !inLineEdit) {
            if (event->type() == QEvent::ShortcutOverride) {
                event->accept();
                return true;
            }
            if (key == Qt::Key_Z) {
                if (mods & Qt::ShiftModifier) OnRedo();
                else OnUndo();
            } else {
                OnRedo();
            }
            event->accept();
            return true;
        }

        if (event->type() == QEvent::ShortcutOverride) {
            bool inSourcesList = (sourcesList_ && fw && sourcesList_->isAncestorOf(fw));
            if (!inLineEdit && !inSpinBox && !inSourcesList) {
                if ((ctrl && (key == Qt::Key_C || key == Qt::Key_V || key == Qt::Key_D ||
                              key == Qt::Key_R || key == Qt::Key_F || key == Qt::Key_E)) ||
                    key == Qt::Key_Delete || key == Qt::Key_Backspace ||
                    key == Qt::Key_F2 || key == Qt::Key_Space ||
                    key == Qt::Key_Left || key == Qt::Key_Right ||
                    key == Qt::Key_Up || key == Qt::Key_Down) {
                    event->accept();
                    return true;
                }
            }
        }
    }
    return QDialog::event(event);
}

void AdvancedDisplayWindow::keyPressEvent(QKeyEvent* event) {
    QDialog::keyPressEvent(event);
}

void AdvancedDisplayWindow::closeEvent(QCloseEvent* event) {
    VideoFeedCapture::Instance().ReleaseAllActiveSources();
    event->accept();
}

void AdvancedDisplayWindow::hideEvent(QHideEvent* event) {
    VideoFeedCapture::Instance().ReleaseAllActiveSources();
    QDialog::hideEvent(event);
}

void AdvancedDisplayWindow::changeEvent(QEvent* event) {
    QDialog::changeEvent(event);
    if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) {
        RepolishWidget(btnSaveClose_);
        if (viewport_) {
            viewport_->RefreshTheme();
        }
    }
}

void AdvancedDisplayWindow::PrepareForShutdown() {
    VideoFeedCapture::Instance().ReleaseAllActiveSources();
    if (viewport_) {
        viewport_->ShutdownDisplay();
    }
    if (isVisible()) {
        hide();
    }
}

void AdvancedDisplayWindow::OnObsThemeChanged() {
    RepolishWidget(this);
    RepolishWidget(btnSaveClose_);
    if (canvasSettings_) {
        canvasSettings_->RefreshPanel();
    }
    if (sourcesList_) {
        sourcesList_->RefreshList();
    }
    if (viewport_) {
        viewport_->RefreshTheme();
    }
}

} // namespace AeriaDisplay
