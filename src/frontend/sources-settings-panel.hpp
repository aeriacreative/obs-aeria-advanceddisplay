#pragma once

#include <QWidget>
#include <QLabel>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QComboBox>
#include "style-constants.hpp"

namespace AeriaDisplay {

class SourcesSettingsPanel : public QWidget {
    Q_OBJECT

public:
    explicit SourcesSettingsPanel(QWidget* parent = nullptr);
    ~SourcesSettingsPanel() override = default;

    void RefreshPanel();

private slots:
    void OnInputValuesChanged();
    void OnOutputCornerChanged();
    void OnOutputTransformChanged();
    void OnSubdivisionChanged(int index);
    void OnCustomSubdivChanged();
    void OnResetPerspective();

private:
    void SetupUI();
    void SetupInputPage();
    void SetupOutputPage();

    QLabel* titleLabel_ = nullptr;
    QLabel* subTitleLabel_ = nullptr;
    QScrollArea* scrollArea_ = nullptr;
    QStackedWidget* stackWidget_ = nullptr;

    // Input Page Controls
    QWidget* inputPage_ = nullptr;
    QDoubleSpinBox* spinInX_ = nullptr;
    QDoubleSpinBox* spinInY_ = nullptr;
    QDoubleSpinBox* spinInLeft_ = nullptr;
    QDoubleSpinBox* spinInTop_ = nullptr;
    QDoubleSpinBox* spinInRight_ = nullptr;
    QDoubleSpinBox* spinInBottom_ = nullptr;
    QDoubleSpinBox* spinInWidth_ = nullptr;
    QDoubleSpinBox* spinInHeight_ = nullptr;
    QDoubleSpinBox* spinInRotation_ = nullptr;
    QPushButton* btnFlipH_ = nullptr;
    QPushButton* btnFlipV_ = nullptr;

    // Output Page Controls
    QWidget* outputPage_ = nullptr;
    QPushButton* btnModeEditPoint_ = nullptr;
    QPushButton* btnModeTransform_ = nullptr;
    QComboBox* comboSubdivision_ = nullptr;
    QWidget* customSubdivBox_ = nullptr;   // shown only for Custom
    QSpinBox* spinSubdivX_ = nullptr;      // columns
    QSpinBox* spinSubdivY_ = nullptr;      // rows
    QPushButton* btnResetWarp_ = nullptr;

    // Corner Pins
    QDoubleSpinBox* spinTL_X_ = nullptr;
    QDoubleSpinBox* spinTL_Y_ = nullptr;
    QDoubleSpinBox* spinTR_X_ = nullptr;
    QDoubleSpinBox* spinTR_Y_ = nullptr;
    QDoubleSpinBox* spinBR_X_ = nullptr;
    QDoubleSpinBox* spinBR_Y_ = nullptr;
    QDoubleSpinBox* spinBL_X_ = nullptr;
    QDoubleSpinBox* spinBL_Y_ = nullptr;

    // Transform
    QDoubleSpinBox* spinOutX_ = nullptr;
    QDoubleSpinBox* spinOutY_ = nullptr;
    QDoubleSpinBox* spinOutWidth_ = nullptr;
    QDoubleSpinBox* spinOutHeight_ = nullptr;
    QDoubleSpinBox* spinOutScaleX_ = nullptr;
    QDoubleSpinBox* spinOutScaleY_ = nullptr;
    QDoubleSpinBox* spinOutRotation_ = nullptr;

    bool updating_ = false;
};

} // namespace AeriaDisplay
