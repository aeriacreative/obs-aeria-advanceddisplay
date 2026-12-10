#pragma once

#include <QWidget>
#include <QLabel>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QSlider>
#include <QElapsedTimer>
#include <QString>
#include <cstdint>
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
    void OnSubdivChanged();
    void OnResetPerspective();
    void OnResetSubdivision();
    void OnOutputFlipChanged();
    void OnTestCardChanged();
    void OnOutputMaskChanged();

private:
    void SetupUI();
    void SetupInputPage();
    void SetupOutputPage();
    void SetupTestCardPage();
    // Coalesce a continuous edit gesture (typing / slider drag) into one undo
    // entry. A different key or a pause longer than the burst window starts a
    // new entry.
    void PushUndoForEdit(const QString& key, const char* description);

    QLabel* titleLabel_ = nullptr;
    QLabel* subTitleLabel_ = nullptr;
    QScrollArea* scrollArea_ = nullptr;
    QStackedWidget* stackWidget_ = nullptr;

    // Input Page Controls
    QWidget* inputPage_ = nullptr;
    QDoubleSpinBox* spinInX_ = nullptr;
    QDoubleSpinBox* spinInY_ = nullptr;
    QDoubleSpinBox* spinInWidth_ = nullptr;
    QDoubleSpinBox* spinInHeight_ = nullptr;
    QWidget* cropRotFlipWidget_ = nullptr; // disembunyikan untuk Frame source
    QDoubleSpinBox* spinInLeft_ = nullptr;
    QDoubleSpinBox* spinInTop_ = nullptr;
    QDoubleSpinBox* spinInRight_ = nullptr;
    QDoubleSpinBox* spinInBottom_ = nullptr;
    QDoubleSpinBox* spinInRotation_ = nullptr;
    QPushButton* btnFlipH_ = nullptr;
    QPushButton* btnFlipV_ = nullptr;

    // Frame Masking (SourceType::Frame)
    QWidget* frameMaskWidget_ = nullptr;
    QDoubleSpinBox* spinMaskLeft_ = nullptr;
    QDoubleSpinBox* spinMaskTop_ = nullptr;
    QDoubleSpinBox* spinMaskRight_ = nullptr;
    QDoubleSpinBox* spinMaskBottom_ = nullptr;
    QDoubleSpinBox* spinMaskFeather_ = nullptr;
    QSlider* sliderMaskFeather_ = nullptr;
    QCheckBox* chkMaskInvert_ = nullptr;
    QPushButton* btnMaskReset_ = nullptr;

    // Coalesce rapid edits (typing / slider drag) into one undo entry.
    QElapsedTimer editUndoTimer_;
    QString editUndoTarget_;
    uint64_t lastHistoryGeneration_ = 0;

    // Output Page Controls
    QWidget* outputPage_ = nullptr;
    QPushButton* btnModeEditPoint_ = nullptr;
    QPushButton* btnModeTransform_ = nullptr;

    // Output Masking (SourceType::OutputMask)
    QWidget* outputMaskWidget_ = nullptr;
    QComboBox* cbMaskShape_ = nullptr;
    QDoubleSpinBox* spinOutMaskFeather_ = nullptr;
    QSlider* sliderOutMaskFeather_ = nullptr;
    QCheckBox* chkOutMaskInvert_ = nullptr;
    QPushButton* btnOutMaskResetShape_ = nullptr;
    QSpinBox* spinSubdivX_ = nullptr;      // columns
    QSpinBox* spinSubdivY_ = nullptr;      // rows
    QWidget* subdivBox_ = nullptr;         // hidden for Output Masking
    QPushButton* btnResetWarp_ = nullptr;
    QPushButton* btnResetSubdiv_ = nullptr;
    QWidget* flipOutBox_ = nullptr;        // hidden for Output Masking
    QPushButton* btnOutFlipH_ = nullptr;
    QPushButton* btnOutFlipV_ = nullptr;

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


    // TestCard (Test Pattern Generator) Page Controls
    QWidget* testcardPage_ = nullptr;
    QPushButton* btnTcAutoColor_ = nullptr;   // klik = warna acak baru
    QSlider* sliderTcBrightness_ = nullptr;   // kecerahan warna sekunder (10..90)
    QSpinBox* spinTcCabinet_ = nullptr;       // ukuran kotak checker (px canvas)
    QCheckBox* chkTcChecker_ = nullptr;
    QCheckBox* chkTcCrosshair_ = nullptr;
    QCheckBox* chkTcCircle_ = nullptr;
    QCheckBox* chkTcShowLabel_ = nullptr;
    QSlider* sliderTcLabelScale_ = nullptr;
    QCheckBox* chkTcGradient_ = nullptr;
    QComboBox* cbTcGradientScope_ = nullptr;

    // Virtual Canvas source feed selector
    QWidget* canvasFeedWidget_ = nullptr;
    QComboBox* cbCanvasFeed_ = nullptr;

    bool updating_ = false;
};

} // namespace AeriaDisplay
