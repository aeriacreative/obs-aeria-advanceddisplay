#pragma once

#include <QWidget>
#include <QLabel>
#include <QComboBox>
#include <QSpinBox>
#include <QPushButton>

namespace AeriaDisplay {

class CanvasSettingsPanel : public QWidget {
    Q_OBJECT

public:
    explicit CanvasSettingsPanel(QWidget* parent = nullptr);
    ~CanvasSettingsPanel() override = default;

    void RefreshPanel();

private slots:
    void OnMonitorIndexChanged(int index);
    void OnSizePresetChanged(int index);
    void OnCustomSizeChanged();
    void OnToggleOutputProjector();
    void OnToggleWindowProjector();

private:
    void SetupUI();

    QLabel* titleLabel_ = nullptr;
    QLabel* subTitleLabel_ = nullptr;
    QComboBox* sizePresetCombo_ = nullptr;
    QSpinBox* spinWidth_ = nullptr;
    QSpinBox* spinHeight_ = nullptr;
    QComboBox* monitorCombo_ = nullptr;
    QPushButton* btnOutputProjector_ = nullptr;
    QPushButton* btnWindowProjector_ = nullptr;
    bool updating_ = false;
};

} // namespace AeriaDisplay
