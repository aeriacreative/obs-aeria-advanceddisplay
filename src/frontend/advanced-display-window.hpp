#pragma once

#include <QDialog>
#include <QPushButton>
#include <QComboBox>
#include <QLabel>
#include "canvas-list-widget.hpp"
#include "sources-list-widget.hpp"
#include "canvas-settings-panel.hpp"
#include "sources-settings-panel.hpp"
#include "interactive-viewport.hpp"

namespace AeriaDisplay {

class AdvancedDisplayWindow : public QDialog {
    Q_OBJECT

public:
    explicit AdvancedDisplayWindow(QWidget* parent = nullptr);
    ~AdvancedDisplayWindow() override = default;

public slots:
    void ShowEditor();
    void PrepareForShutdown();
    void OnObsThemeChanged();

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void changeEvent(QEvent* event) override;

private slots:
    void OnTabInputClicked();
    void OnTabOutputClicked();
    void OnEditPointClicked();
    void OnTransformClicked();
    void OnZoomIn();
    void OnZoomOut();
    void OnScalePresetChanged(int index);
    void OnToggleSnap();
    void OnToggleHandTool();
    void OnUndo();
    void OnRedo();
    void OnConfigMenu();
    void OnExportConfig();
    void OnImportConfig();
    void OnSaveAndClose();
    void OnCancel();

private:
    void SetupUI();
    void UpdateTabAndModeUI();
    void SyncActiveSources();

    // Left Column
    CanvasListWidget* canvasList_ = nullptr;
    SourcesListWidget* sourcesList_ = nullptr;

    // Center Column
    QPushButton* btnTabInput_ = nullptr;
    QPushButton* btnTabOutput_ = nullptr;
    QPushButton* btnModeEditPoint_ = nullptr;
    QPushButton* btnModeTransform_ = nullptr;
    InteractiveViewport* viewport_ = nullptr;

    // Bottom Toolbar
    MiniIconButton* btnZoomOut_ = nullptr;
    QLabel* lblZoom_ = nullptr;
    MiniIconButton* btnZoomIn_ = nullptr;
    QComboBox* comboScalePreset_ = nullptr;
    MiniIconButton* btnSnap_ = nullptr;
    MiniIconButton* btnHand_ = nullptr;
    MiniIconButton* btnUndo_ = nullptr;
    MiniIconButton* btnRedo_ = nullptr;
    MiniIconButton* btnConfig_ = nullptr;
    QPushButton* btnCancel_ = nullptr;
    QPushButton* btnSaveClose_ = nullptr;

    // Right Column
    CanvasSettingsPanel* canvasSettings_ = nullptr;
    SourcesSettingsPanel* sourcesSettings_ = nullptr;

    // Backup state for Cancel
    std::string backup_config_json_;
};

} // namespace AeriaDisplay
