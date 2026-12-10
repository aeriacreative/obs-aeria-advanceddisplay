#include "sources-settings-panel.hpp"
#include "core/display-model.hpp"
#include <obs-module.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <algorithm>
#include <cmath>
#include <QCheckBox>
#include <QComboBox>
#include <QSlider>
#include <QSignalBlocker>
#include <QColorDialog>
#include <QRandomGenerator>
#include <QGroupBox>
#include <QFrame>
namespace AeriaDisplay {

SourcesSettingsPanel::SourcesSettingsPanel(QWidget* parent) : QWidget(parent) {
    SetupUI();
    RefreshPanel();

    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, &SourcesSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::SourceTransformChanged, this, &SourcesSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::SourceListChanged, this, &SourcesSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::TabChanged, this, &SourcesSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::EditModeChanged, this, &SourcesSettingsPanel::RefreshPanel);
}

void SourcesSettingsPanel::SetupUI() {
    setMinimumWidth(280); // lock panel minimum so spinboxes/arrows stay readable
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 4, 6, 6);
    mainLayout->setSpacing(6);

    titleLabel_ = CreateSectionTitleLabel(obs_module_text("SourcesSettings"), this);
    mainLayout->addWidget(titleLabel_);

    subTitleLabel_ = new QLabel("Settings for Frame 1", this);
    subTitleLabel_->setEnabled(false);
    QFont subF = subTitleLabel_->font();
    subF.setPointSize(9);
    subTitleLabel_->setFont(subF);
    mainLayout->addWidget(subTitleLabel_);

    scrollArea_ = new QScrollArea(this);
    scrollArea_->setWidgetResizable(true);
    scrollArea_->setFrameShape(QFrame::NoFrame);
    scrollArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scrollArea_->viewport()->setAutoFillBackground(false);

    stackWidget_ = new QStackedWidget(scrollArea_);
    stackWidget_->setMinimumWidth(265); // ensures content is not squished when panel is narrow
    SetupInputPage();
    SetupOutputPage();
    SetupTestCardPage();
    scrollArea_->setWidget(stackWidget_);
    mainLayout->addWidget(scrollArea_, 1);
}

static QDoubleSpinBox* CreateCoordSpinBox(QWidget* parent, double minVal = -10000.0, double maxVal = 20000.0) {
    auto* sp = new QDoubleSpinBox(parent);
    sp->setRange(minVal, maxVal);
    sp->setDecimals(0);
    sp->setSingleStep(1.0);
    sp->setFixedHeight(24);
    sp->setMinimumWidth(85);
    sp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return sp;
}

void SourcesSettingsPanel::SetupInputPage() {
    inputPage_ = new QWidget(stackWidget_);
    auto* grid = new QGridLayout(inputPage_);
    grid->setContentsMargins(0, 4, 4, 4);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(1, 1);

    auto addRow = [&](int row, const QString& label, QDoubleSpinBox*& sp, double minVal = -10000.0) {
        auto* lbl = new QLabel(label, inputPage_);
        lbl->setMinimumWidth(90);
        grid->addWidget(lbl, row, 0);
        sp = CreateCoordSpinBox(inputPage_, minVal);
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnInputValuesChanged);
        grid->addWidget(sp, row, 1);
    };

    // Baris selalu tampil: X, Y, Width, Height
    addRow(0, "X:", spinInX_);
    addRow(1, "Y:", spinInY_);
    addRow(2, "Width:", spinInWidth_, 1.0);
    addRow(3, "Height:", spinInHeight_, 1.0);

    // --- Canvas Feed (hanya untuk Virtual Canvas source) ---
    canvasFeedWidget_ = new QWidget(inputPage_);
    auto* cfLayout = new QHBoxLayout(canvasFeedWidget_);
    cfLayout->setContentsMargins(0, 0, 0, 0);
    cfLayout->setSpacing(6);
    auto* lblFeed = new QLabel("Canvas Feed:", canvasFeedWidget_);
    lblFeed->setMinimumWidth(90);
    cfLayout->addWidget(lblFeed);
    cbCanvasFeed_ = new QComboBox(canvasFeedWidget_);
    cbCanvasFeed_->addItem("Canvas Input");
    cbCanvasFeed_->addItem("Canvas Output");
    cbCanvasFeed_->setFixedHeight(24);
    cfLayout->addWidget(cbCanvasFeed_);
    canvasFeedWidget_->setVisible(false);
    grid->addWidget(canvasFeedWidget_, 4, 0, 1, 2);
    connect(cbCanvasFeed_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (updating_) return;
        auto* s = DisplayModel::Instance().GetSelectedSource();
        auto* c = DisplayModel::Instance().GetActiveCanvas();
        if (!s || !c || s->type != SourceType::Canvas) return;
        CanvasFeed feed = (idx == 1) ? CanvasFeed::Output : CanvasFeed::Input;
        if (s->canvas_feed == feed) return;
        PushUndoForEdit("feed:" + QString::fromStdString(s->id), "Canvas Feed");
        DisplayModel::Instance().UpdateSourceCanvasFeed(c->id, s->id, feed);
    });

    // --- Grup Crop/Rotation/Flip: hanya tampil untuk non-Frame source ---
    cropRotFlipWidget_ = new QWidget(inputPage_);
    auto* crfGrid = new QGridLayout(cropRotFlipWidget_);
    crfGrid->setContentsMargins(0, 0, 0, 0);
    crfGrid->setHorizontalSpacing(6);
    crfGrid->setVerticalSpacing(6);
    crfGrid->setColumnStretch(1, 1);

    auto addCrfRow = [&](int row, const QString& label, QDoubleSpinBox*& sp, double minVal = 0.0) {
        auto* lbl = new QLabel(label, cropRotFlipWidget_);
        lbl->setMinimumWidth(90);
        crfGrid->addWidget(lbl, row, 0);
        sp = CreateCoordSpinBox(cropRotFlipWidget_, minVal);
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnInputValuesChanged);
        crfGrid->addWidget(sp, row, 1);
    };

    addCrfRow(0, "Left (Crop):", spinInLeft_, 0.0);
    addCrfRow(1, "Top (Crop):", spinInTop_, 0.0);
    addCrfRow(2, "Right (Crop):", spinInRight_, 0.0);
    addCrfRow(3, "Bottom (Crop):", spinInBottom_, 0.0);
    addCrfRow(4, "Rotation:", spinInRotation_, -360.0);
    spinInRotation_->setRange(-360.0, 360.0);
    spinInRotation_->setSuffix("°");
    spinInRotation_->setDecimals(2);
    spinInRotation_->setSingleStep(0.1);

    // Flip Buttons
    auto* lblFlip = new QLabel("Flip:", cropRotFlipWidget_);
    lblFlip->setMinimumWidth(90);
    crfGrid->addWidget(lblFlip, 5, 0);
    auto* flipBox = new QWidget(cropRotFlipWidget_);
    auto* flipLayout = new QHBoxLayout(flipBox);
    flipLayout->setContentsMargins(0, 0, 0, 0);
    flipLayout->setSpacing(6);
    btnFlipH_ = new QPushButton("Horizontal", flipBox);
    btnFlipH_->setCheckable(true);
    btnFlipH_->setFixedHeight(24);
    btnFlipH_->setCursor(Qt::PointingHandCursor);
    connect(btnFlipH_, &QPushButton::toggled, this, &SourcesSettingsPanel::OnInputValuesChanged);
    flipLayout->addWidget(btnFlipH_);
    btnFlipV_ = new QPushButton("Vertical", flipBox);
    btnFlipV_->setCheckable(true);
    btnFlipV_->setFixedHeight(24);
    btnFlipV_->setCursor(Qt::PointingHandCursor);
    connect(btnFlipV_, &QPushButton::toggled, this, &SourcesSettingsPanel::OnInputValuesChanged);
    flipLayout->addWidget(btnFlipV_);
    crfGrid->addWidget(flipBox, 5, 1);
    crfGrid->setRowStretch(6, 1);

    grid->addWidget(cropRotFlipWidget_, 5, 0, 1, 2);

    // --- Frame Masking: hanya tampil untuk Frame source ---
    frameMaskWidget_ = new QWidget(inputPage_);
    auto* fmGrid = new QGridLayout(frameMaskWidget_);
    fmGrid->setContentsMargins(0, 0, 0, 0);
    fmGrid->setHorizontalSpacing(6);
    fmGrid->setVerticalSpacing(6);
    fmGrid->setColumnStretch(1, 1);
    fmGrid->setColumnStretch(3, 1);

    auto addMaskSpin = [&](int row, int col, const QString& label, QDoubleSpinBox*& sp, double maxVal) {
        auto* lbl = new QLabel(label, frameMaskWidget_);
        lbl->setMinimumWidth(70);
        fmGrid->addWidget(lbl, row, col);
        sp = CreateCoordSpinBox(frameMaskWidget_, 0.0, maxVal);
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnInputValuesChanged);
        fmGrid->addWidget(sp, row, col + 1);
    };

    auto* lblMaskHeader = new QLabel("Masking (Frame):", frameMaskWidget_);
    fmGrid->addWidget(lblMaskHeader, 0, 0, 1, 4);

    addMaskSpin(1, 0, "Left:", spinMaskLeft_, 20000.0);
    addMaskSpin(1, 2, "Top:", spinMaskTop_, 20000.0);
    addMaskSpin(2, 0, "Right:", spinMaskRight_, 20000.0);
    addMaskSpin(2, 2, "Bottom:", spinMaskBottom_, 20000.0);

    auto* lblFeather = new QLabel("Feather:", frameMaskWidget_);
    lblFeather->setMinimumWidth(70);
    fmGrid->addWidget(lblFeather, 3, 0);
    spinMaskFeather_ = CreateCoordSpinBox(frameMaskWidget_, 0.0, 2000.0);
    connect(spinMaskFeather_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (sliderMaskFeather_) {
            QSignalBlocker blocker(sliderMaskFeather_);
            sliderMaskFeather_->setValue(static_cast<int>(std::lround(v)));
        }
        OnInputValuesChanged();
    });
    fmGrid->addWidget(spinMaskFeather_, 3, 1);

    // Slider pelengkap untuk Feather: drag cepat, nilai tetap sinkron dengan spinbox.
    sliderMaskFeather_ = new QSlider(Qt::Horizontal, frameMaskWidget_);
    sliderMaskFeather_->setRange(0, 500);
    sliderMaskFeather_->setSingleStep(1);
    sliderMaskFeather_->setPageStep(10);
    sliderMaskFeather_->setFixedHeight(24);
    sliderMaskFeather_->setCursor(Qt::PointingHandCursor);
    connect(sliderMaskFeather_, &QSlider::valueChanged, this, [this](int v) {
        if (updating_ || !spinMaskFeather_) return;
        spinMaskFeather_->setValue(static_cast<double>(v));
    });
    fmGrid->addWidget(sliderMaskFeather_, 3, 2, 1, 2);

    chkMaskInvert_ = new QCheckBox("Invert Mask", frameMaskWidget_);
    connect(chkMaskInvert_, &QCheckBox::toggled, this, &SourcesSettingsPanel::OnInputValuesChanged);
    fmGrid->addWidget(chkMaskInvert_, 4, 0, 1, 4);

    btnMaskReset_ = new QPushButton("Reset Mask", frameMaskWidget_);
    btnMaskReset_->setFixedHeight(24);
    btnMaskReset_->setCursor(Qt::PointingHandCursor);
    connect(btnMaskReset_, &QPushButton::clicked, this, [this]() {
        if (updating_) return;
        updating_ = true;
        spinMaskLeft_->setValue(0.0);
        spinMaskTop_->setValue(0.0);
        spinMaskRight_->setValue(0.0);
        spinMaskBottom_->setValue(0.0);
        spinMaskFeather_->setValue(0.0);
        chkMaskInvert_->setChecked(false);
        updating_ = false;
        OnInputValuesChanged();
    });
    fmGrid->addWidget(btnMaskReset_, 5, 0, 1, 4);

    frameMaskWidget_->setVisible(false);
    grid->addWidget(frameMaskWidget_, 6, 0, 1, 2);

    grid->setRowStretch(7, 1);

    stackWidget_->addWidget(inputPage_);
}

void SourcesSettingsPanel::SetupOutputPage() {
    outputPage_ = new QWidget(stackWidget_);
    auto* layout = new QVBoxLayout(outputPage_);
    layout->setContentsMargins(0, 4, 4, 4);
    layout->setSpacing(6);

    // Mode Toggle Buttons
    auto* modeBox = new QWidget(outputPage_);
    auto* modeLayout = new QHBoxLayout(modeBox);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(6);

    btnModeEditPoint_ = new QPushButton("Edit Point", modeBox);
    btnModeEditPoint_->setCheckable(true);
    btnModeEditPoint_->setFixedHeight(24);
    btnModeEditPoint_->setCursor(Qt::PointingHandCursor);
    connect(btnModeEditPoint_, &QPushButton::clicked, this, [this]() {
        DisplayModel::Instance().SetEditMode(OutputEditMode::EditPoint);
    });
    modeLayout->addWidget(btnModeEditPoint_);

    btnModeTransform_ = new QPushButton("Transform", modeBox);
    btnModeTransform_->setCheckable(true);
    btnModeTransform_->setFixedHeight(24);
    btnModeTransform_->setCursor(Qt::PointingHandCursor);
    connect(btnModeTransform_, &QPushButton::clicked, this, [this]() {
        DisplayModel::Instance().SetEditMode(OutputEditMode::Transform);
    });
    modeLayout->addWidget(btnModeTransform_);
    layout->addWidget(modeBox);

    // --- Output Masking (hanya untuk SourceType::OutputMask) ---
    outputMaskWidget_ = new QWidget(outputPage_);
    auto* omGrid = new QGridLayout(outputMaskWidget_);
    omGrid->setContentsMargins(0, 0, 0, 0);
    omGrid->setHorizontalSpacing(6);
    omGrid->setVerticalSpacing(6);
    omGrid->setColumnStretch(1, 1);

    auto* lblMaskTitle = new QLabel("Output Masking:", outputMaskWidget_);
    omGrid->addWidget(lblMaskTitle, 0, 0, 1, 2);

    auto* lblShape = new QLabel("Shape:", outputMaskWidget_);
    lblShape->setMinimumWidth(70);
    omGrid->addWidget(lblShape, 1, 0);
    cbMaskShape_ = new QComboBox(outputMaskWidget_);
    cbMaskShape_->addItem("Rectangle");
    cbMaskShape_->addItem("Circle");
    cbMaskShape_->setFixedHeight(24);
    omGrid->addWidget(cbMaskShape_, 1, 1);
    connect(cbMaskShape_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &SourcesSettingsPanel::OnOutputMaskChanged);

    auto* lblMFeather = new QLabel("Feather:", outputMaskWidget_);
    lblMFeather->setMinimumWidth(70);
    omGrid->addWidget(lblMFeather, 2, 0);
    spinOutMaskFeather_ = CreateCoordSpinBox(outputMaskWidget_, 0.0, 2000.0);
    connect(spinOutMaskFeather_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
        if (sliderOutMaskFeather_) {
            QSignalBlocker blocker(sliderOutMaskFeather_);
            sliderOutMaskFeather_->setValue(static_cast<int>(std::lround(v)));
        }
        OnOutputMaskChanged();
    });
    omGrid->addWidget(spinOutMaskFeather_, 2, 1);

    sliderOutMaskFeather_ = new QSlider(Qt::Horizontal, outputMaskWidget_);
    sliderOutMaskFeather_->setRange(0, 500);
    sliderOutMaskFeather_->setSingleStep(1);
    sliderOutMaskFeather_->setPageStep(10);
    sliderOutMaskFeather_->setFixedHeight(24);
    sliderOutMaskFeather_->setCursor(Qt::PointingHandCursor);
    connect(sliderOutMaskFeather_, &QSlider::valueChanged, this, [this](int v) {
        if (updating_ || !spinOutMaskFeather_) return;
        spinOutMaskFeather_->setValue(static_cast<double>(v));
    });
    omGrid->addWidget(sliderOutMaskFeather_, 3, 0, 1, 2);

    chkOutMaskInvert_ = new QCheckBox("Invert Mask", outputMaskWidget_);
    connect(chkOutMaskInvert_, &QCheckBox::toggled, this, &SourcesSettingsPanel::OnOutputMaskChanged);
    omGrid->addWidget(chkOutMaskInvert_, 4, 0, 1, 2);

    btnOutMaskResetShape_ = new QPushButton("Reset Mask", outputMaskWidget_);
    btnOutMaskResetShape_->setFixedHeight(24);
    btnOutMaskResetShape_->setCursor(Qt::PointingHandCursor);
    connect(btnOutMaskResetShape_, &QPushButton::clicked, this, [this]() {
        if (updating_) return;
        auto* src = DisplayModel::Instance().GetSelectedSource();
        auto* canvas = DisplayModel::Instance().GetActiveCanvas();
        if (!src || !canvas || src->locked || !IsOutputMaskType(src->type)) return;

        OutputMaskSettings om = src->output_mask;
        om.feather = 0.0f;
        om.invert = false;
        if (om.shape != MaskShape::Circle) om.ResetRectPoints();

        updating_ = true;
        spinOutMaskFeather_->setValue(0.0);
        if (sliderOutMaskFeather_) {
            QSignalBlocker blocker(sliderOutMaskFeather_);
            sliderOutMaskFeather_->setValue(0);
        }
        chkOutMaskInvert_->setChecked(false);
        updating_ = false;

        DisplayModel::Instance().PushUndoState("Reset Mask");
        DisplayModel::Instance().UpdateOutputMaskSettings(canvas->id, src->id, om);
    });
    omGrid->addWidget(btnOutMaskResetShape_, 5, 0, 1, 2);

    outputMaskWidget_->setVisible(false);
    layout->addWidget(outputMaskWidget_);

    // Subdivision X/Y — direct spinboxes (no dropdown)
    subdivBox_ = new QWidget(outputPage_);
    auto* subGridBox = subdivBox_;
    auto* subGridLayout = new QGridLayout(subGridBox);
    subGridLayout->setContentsMargins(0, 0, 0, 0);
    subGridLayout->setHorizontalSpacing(6);
    subGridLayout->setVerticalSpacing(4);
    subGridLayout->setColumnStretch(1, 1);

    auto* lblSubX = new QLabel("Sub X:", subGridBox);
    lblSubX->setMinimumWidth(68);
    spinSubdivX_ = new QSpinBox(subGridBox);
    spinSubdivX_->setRange(1, 32);
    spinSubdivX_->setValue(1);
    spinSubdivX_->setFixedHeight(24);
    spinSubdivX_->setMinimumWidth(80);
    spinSubdivX_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    spinSubdivX_->setToolTip("Subdivision columns (horizontal)");
    connect(spinSubdivX_, QOverload<int>::of(&QSpinBox::valueChanged), this, &SourcesSettingsPanel::OnSubdivChanged);
    subGridLayout->addWidget(lblSubX, 0, 0);
    subGridLayout->addWidget(spinSubdivX_, 0, 1);

    auto* lblSubY = new QLabel("Sub Y:", subGridBox);
    lblSubY->setMinimumWidth(68);
    spinSubdivY_ = new QSpinBox(subGridBox);
    spinSubdivY_->setRange(1, 32);
    spinSubdivY_->setValue(1);
    spinSubdivY_->setFixedHeight(24);
    spinSubdivY_->setMinimumWidth(80);
    spinSubdivY_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    spinSubdivY_->setToolTip("Subdivision rows (vertical)");
    connect(spinSubdivY_, QOverload<int>::of(&QSpinBox::valueChanged), this, &SourcesSettingsPanel::OnSubdivChanged);
    subGridLayout->addWidget(lblSubY, 1, 0);
    subGridLayout->addWidget(spinSubdivY_, 1, 1);

    layout->addWidget(subGridBox);
    // 4 Corner Pins
    auto* cornersBox = new QWidget(outputPage_);
    auto* cornersGrid = new QGridLayout(cornersBox);
    cornersGrid->setContentsMargins(0, 0, 0, 0);
    cornersGrid->setHorizontalSpacing(5);
    cornersGrid->setVerticalSpacing(5);
    cornersGrid->setColumnStretch(1, 1);
    cornersGrid->setColumnStretch(2, 1);

    auto addCornerRow = [&](int row, const QString& label, QDoubleSpinBox*& spX, QDoubleSpinBox*& spY) {
        auto* lbl = new QLabel(label, cornersBox);
        lbl->setFixedWidth(26);
        QFont cf = lbl->font();
        cf.setBold(true);
        lbl->setFont(cf);
        cornersGrid->addWidget(lbl, row, 0);
        spX = CreateCoordSpinBox(cornersBox);
        spY = CreateCoordSpinBox(cornersBox);
        connect(spX, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnOutputCornerChanged);
        connect(spY, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnOutputCornerChanged);
        cornersGrid->addWidget(spX, row, 1);
        cornersGrid->addWidget(spY, row, 2);
    };

    addCornerRow(0, "TL:", spinTL_X_, spinTL_Y_);
    addCornerRow(1, "TR:", spinTR_X_, spinTR_Y_);
    addCornerRow(2, "BR:", spinBR_X_, spinBR_Y_);
    addCornerRow(3, "BL:", spinBL_X_, spinBL_Y_);
    layout->addWidget(cornersBox);

    // Reset Perspective Button
    btnResetWarp_ = new QPushButton(obs_module_text("ResetPerspective"), outputPage_);
    btnResetWarp_->setFixedHeight(26);
    btnResetWarp_->setCursor(Qt::PointingHandCursor);
    connect(btnResetWarp_, &QPushButton::clicked, this, &SourcesSettingsPanel::OnResetPerspective);
    layout->addWidget(btnResetWarp_);

    // Reset Subdivision Button
    btnResetSubdiv_ = new QPushButton(obs_module_text("ResetSubdivision"), outputPage_);
    btnResetSubdiv_->setFixedHeight(26);
    btnResetSubdiv_->setCursor(Qt::PointingHandCursor);
    connect(btnResetSubdiv_, &QPushButton::clicked, this, &SourcesSettingsPanel::OnResetSubdivision);
    layout->addWidget(btnResetSubdiv_);

    // Flip Output Buttons (membalik konten dalam frame, bukan frame itu sendiri)
    flipOutBox_ = new QWidget(outputPage_);
    auto* flipOutBox = flipOutBox_;
    auto* flipOutLayout = new QHBoxLayout(flipOutBox);
    flipOutLayout->setContentsMargins(0, 0, 0, 0);
    flipOutLayout->setSpacing(6);

    auto* lblFlipOut = new QLabel("Flip:", outputPage_);
    lblFlipOut->setMinimumWidth(50);
    flipOutLayout->addWidget(lblFlipOut);

    btnOutFlipH_ = new QPushButton("Horizontal", flipOutBox);
    btnOutFlipH_->setCheckable(true);
    btnOutFlipH_->setFixedHeight(24);
    btnOutFlipH_->setCursor(Qt::PointingHandCursor);
    btnOutFlipH_->setToolTip("Flip frame content horizontally (left-right)");
    connect(btnOutFlipH_, &QPushButton::toggled, this, &SourcesSettingsPanel::OnOutputFlipChanged);
    flipOutLayout->addWidget(btnOutFlipH_);

    btnOutFlipV_ = new QPushButton("Vertical", flipOutBox);
    btnOutFlipV_->setCheckable(true);
    btnOutFlipV_->setFixedHeight(24);
    btnOutFlipV_->setCursor(Qt::PointingHandCursor);
    btnOutFlipV_->setToolTip("Flip frame content vertically (top-bottom)");
    connect(btnOutFlipV_, &QPushButton::toggled, this, &SourcesSettingsPanel::OnOutputFlipChanged);
    flipOutLayout->addWidget(btnOutFlipV_);

    layout->addWidget(flipOutBox);

    // Output Transform Grid (Pos X, Pos Y, Scale, Rotation)
    auto* trGrid = new QGridLayout();
    trGrid->setContentsMargins(0, 0, 0, 0);
    trGrid->setHorizontalSpacing(6);
    trGrid->setVerticalSpacing(5);
    trGrid->setColumnStretch(1, 1);

    auto addTrRow = [&](int row, const QString& label, QDoubleSpinBox*& sp) {
        auto* lbl = new QLabel(label, outputPage_);
        lbl->setMinimumWidth(68);
        trGrid->addWidget(lbl, row, 0);
        sp = CreateCoordSpinBox(outputPage_);
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnOutputTransformChanged);
        trGrid->addWidget(sp, row, 1);
    };

    addTrRow(0, "Pos X:", spinOutX_);
    addTrRow(1, "Pos Y:", spinOutY_);
    addTrRow(2, "Width:", spinOutWidth_);
    addTrRow(3, "Height:", spinOutHeight_);
    addTrRow(4, "Scale X:", spinOutScaleX_);
    addTrRow(5, "Scale Y:", spinOutScaleY_);
    addTrRow(6, "Rotation:", spinOutRotation_);
    spinOutRotation_->setRange(-360.0, 360.0);
    spinOutRotation_->setSuffix("°");

    // Scale and Rotation keep decimals (they are ratios/degrees, not pixel integers)
    spinOutScaleX_->setDecimals(2);
    spinOutScaleX_->setSingleStep(0.01);
    spinOutScaleX_->setRange(-100.0, 100.0);
    spinOutScaleY_->setDecimals(2);
    spinOutScaleY_->setSingleStep(0.01);
    spinOutScaleY_->setRange(-100.0, 100.0);
    spinOutRotation_->setDecimals(2);
    spinOutRotation_->setSingleStep(0.1);

    layout->addLayout(trGrid);
    layout->addStretch(1);

    stackWidget_->addWidget(outputPage_);
}


void SourcesSettingsPanel::SetupTestCardPage() {
    testcardPage_ = new QWidget(stackWidget_);
    auto* grid = new QGridLayout(testcardPage_);
    grid->setContentsMargins(0, 4, 4, 4);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(6);
    grid->setColumnStretch(1, 1);
    int row = 0;

    // --- Color ---
    auto* colorGroup = new QGroupBox("Color", testcardPage_);
    auto* colorLayout = new QVBoxLayout(colorGroup);
    colorLayout->setSpacing(4);

    btnTcAutoColor_ = new QPushButton("Auto Color (random)", colorGroup);
    btnTcAutoColor_->setFixedHeight(26);
    btnTcAutoColor_->setCursor(Qt::PointingHandCursor);
    btnTcAutoColor_->setToolTip("Click to assign a new random color to every Frame");
    colorLayout->addWidget(btnTcAutoColor_);

    auto* colorLabel2 = new QLabel("2nd Color (brightness):", colorGroup);
    sliderTcBrightness_ = new QSlider(Qt::Horizontal, colorGroup);
    sliderTcBrightness_->setRange(10, 90);
    sliderTcBrightness_->setValue(50);
    colorLayout->addWidget(colorLabel2);
    colorLayout->addWidget(sliderTcBrightness_);

    grid->addWidget(colorGroup, row++, 0, 1, 2);

    // --- Test Pattern ---
    auto* patternGroup = new QGroupBox("Test Pattern", testcardPage_);
    auto* patternLayout = new QVBoxLayout(patternGroup);
    patternLayout->setSpacing(4);

    chkTcChecker_ = new QCheckBox("Checker", patternGroup);
    chkTcChecker_->setChecked(true);
    chkTcCrosshair_ = new QCheckBox("Crosshair (diagonal)", patternGroup);
    chkTcCrosshair_->setChecked(true);
    chkTcCircle_ = new QCheckBox("Center Circle", patternGroup);
    chkTcCircle_->setChecked(true);
    patternLayout->addWidget(chkTcChecker_);
    patternLayout->addWidget(chkTcCrosshair_);
    patternLayout->addWidget(chkTcCircle_);

    auto* cabRow = new QHBoxLayout();
    cabRow->addWidget(new QLabel("Square size (px):", patternGroup));
    spinTcCabinet_ = new QSpinBox(patternGroup);
    spinTcCabinet_->setRange(8, 1024);
    spinTcCabinet_->setValue(64);
    spinTcCabinet_->setFixedHeight(24);
    cabRow->addWidget(spinTcCabinet_);
    patternLayout->addLayout(cabRow);

    grid->addWidget(patternGroup, row++, 0, 1, 2);

    // --- Label Info ---
    auto* labelGroup = new QGroupBox("Label Info", testcardPage_);
    auto* labelLayout = new QVBoxLayout(labelGroup);
    labelLayout->setSpacing(4);

    chkTcShowLabel_ = new QCheckBox("Show label (name, SIZE, X Y)", labelGroup);
    chkTcShowLabel_->setChecked(true);
    labelLayout->addWidget(chkTcShowLabel_);

    auto* labelScaleLbl = new QLabel("Label scale:", labelGroup);
    sliderTcLabelScale_ = new QSlider(Qt::Horizontal, labelGroup);
    sliderTcLabelScale_->setRange(50, 300); // 0.5x ~ 3.0x (x100)
    sliderTcLabelScale_->setValue(100);
    labelLayout->addWidget(labelScaleLbl);
    labelLayout->addWidget(sliderTcLabelScale_);

    grid->addWidget(labelGroup, row++, 0, 1, 2);

    // --- Motion Test ---
    auto* motionGroup = new QGroupBox("Motion Test", testcardPage_);
    auto* motionLayout = new QVBoxLayout(motionGroup);
    motionLayout->setSpacing(4);

    chkTcGradient_ = new QCheckBox("Gradient sweep (white band)", motionGroup);
    motionLayout->addWidget(chkTcGradient_);

    cbTcGradientScope_ = new QComboBox(motionGroup);
    cbTcGradientScope_->addItem("Whole canvas");
    cbTcGradientScope_->addItem("Per frame");
    motionLayout->addWidget(cbTcGradientScope_);

    grid->addWidget(motionGroup, row++, 0, 1, 2);
    grid->setRowStretch(row, 1);

    stackWidget_->addWidget(testcardPage_);

    // Signals
    connect(btnTcAutoColor_, &QPushButton::clicked, this, [this]() {
        auto* src = DisplayModel::Instance().GetSelectedSource();
        if (!src || !IsTestCardType(src->type)) return;
        DisplayModel::Instance().PushUndoState("Randomize TestCard Color");
        src->testcard.seed = static_cast<uint32_t>(QRandomGenerator::global()->generate() | 1u);
        OnTestCardChanged();
    });
    connect(sliderTcBrightness_, &QSlider::valueChanged, this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(spinTcCabinet_, QOverload<int>::of(&QSpinBox::valueChanged), this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(chkTcChecker_, &QCheckBox::toggled, this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(chkTcCrosshair_, &QCheckBox::toggled, this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(chkTcCircle_, &QCheckBox::toggled, this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(chkTcShowLabel_, &QCheckBox::toggled, this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(sliderTcLabelScale_, &QSlider::valueChanged, this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(chkTcGradient_, &QCheckBox::toggled, this, &SourcesSettingsPanel::OnTestCardChanged);
    connect(cbTcGradientScope_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SourcesSettingsPanel::OnTestCardChanged);
}

void SourcesSettingsPanel::OnTestCardChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    if (!src || !IsTestCardType(src->type)) return;

    // Seed diubah hanya lewat tombol Auto Color; di sini dipertahankan dari model.
    TestCardSettings tc = src->testcard;
    tc.brightness     = sliderTcBrightness_->value();
    tc.cabinet_size   = spinTcCabinet_->value();
    tc.draw_checker   = chkTcChecker_->isChecked();
    tc.draw_crosshair = chkTcCrosshair_->isChecked();
    tc.draw_circle    = chkTcCircle_->isChecked();
    tc.show_label     = chkTcShowLabel_->isChecked();
    tc.label_scale    = sliderTcLabelScale_->value() / 100.0f;
    tc.gradient_sweep     = chkTcGradient_->isChecked();
    tc.gradient_per_frame = (cbTcGradientScope_->currentIndex() == 1);
    const TestCardSettings& old = src->testcard;
    bool changed =
        tc.brightness != old.brightness ||
        tc.cabinet_size != old.cabinet_size ||
        tc.draw_checker != old.draw_checker ||
        tc.draw_crosshair != old.draw_crosshair ||
        tc.draw_circle != old.draw_circle ||
        tc.show_label != old.show_label ||
        std::fabs(tc.label_scale - old.label_scale) > 0.001f ||
        tc.gradient_sweep != old.gradient_sweep ||
        tc.gradient_per_frame != old.gradient_per_frame;
    if (changed) {
        PushUndoForEdit("tc:" + QString::fromStdString(src->id), "Edit TestCard");
    }
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (canvas) DisplayModel::Instance().UpdateTestCardSettings(canvas->id, src->id, tc);
}

void SourcesSettingsPanel::OnOutputMaskChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked || !IsOutputMaskType(src->type)) return;

    OutputMaskSettings om = src->output_mask;
    MaskShape newShape = static_cast<MaskShape>(std::clamp(cbMaskShape_->currentIndex(), 0, 1));
    om.shape = newShape;
    om.feather = static_cast<float>(spinOutMaskFeather_->value());
    om.invert = chkOutMaskInvert_->isChecked();
    om.EnsureValid();

    bool changed = (om.shape != src->output_mask.shape) ||
                   std::fabs(om.feather - src->output_mask.feather) > 0.01f ||
                   (om.invert != src->output_mask.invert);
    if (!changed) {
        DisplayModel::Instance().UpdateOutputMaskSettings(canvas->id, src->id, om);
        return;
    }

    // Undo burst: perubahan shape/feather/invert beruntun digabung menjadi satu
    // entri supaya satu undo tidak menghapus seluruh pengaturan mask.
    PushUndoForEdit("om:" + QString::fromStdString(src->id), "Edit Output Mask");

    DisplayModel::Instance().UpdateOutputMaskSettings(canvas->id, src->id, om);
}

void SourcesSettingsPanel::PushUndoForEdit(const QString& key, const char* description) {
    const bool sameBurst = (editUndoTarget_ == key) && editUndoTimer_.isValid() &&
                           editUndoTimer_.elapsed() <= 600;
    if (sameBurst) {
        editUndoTimer_.restart();
        return;
    }
    DisplayModel::Instance().PushUndoState(description);
    editUndoTarget_ = key;
    editUndoTimer_.restart();
}

void SourcesSettingsPanel::RefreshPanel() {
    // After Undo/Redo the model history jumped; never merge a new edit with the
    // burst that was in progress before the jump.
    const uint64_t historyGen = DisplayModel::Instance().GetHistoryGeneration();
    if (historyGen != lastHistoryGeneration_) {
        lastHistoryGeneration_ = historyGen;
        editUndoTarget_.clear();
        editUndoTimer_.invalidate();
    }

    updating_ = true;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    if (!src) {
        subTitleLabel_->setText("No item selected");
        inputPage_->setEnabled(false);
        outputPage_->setEnabled(false);
        updating_ = false;
        return;
    }

    bool editable = !src->locked;
    inputPage_->setEnabled(editable);
    outputPage_->setEnabled(editable);
    QString title = QString("Settings for %1").arg(QString::fromStdString(src->name));
    const auto& selIds = DisplayModel::Instance().GetSelectedSourceIds();
    if (selIds.size() > 1) {
        title += QString(" (+%1 selected)").arg(static_cast<int>(selIds.size()) - 1);
    }
    if (src->locked) {
        title += " (Locked)";
    }
    subTitleLabel_->setText(title);

    // Sync Page with Tab
    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();
    bool isInput = (activeTab == CanvasViewTab::Input);
    bool isTestCard = IsTestCardType(src->type);
    bool isOutMask = IsOutputMaskType(src->type);
    // Output Masking hanya punya halaman Output (shape + quad transform),
    // jadi tetap tampilkan halaman itu walau tab Input aktif.
    bool showInputPage = isInput && !isTestCard && !isOutMask;
    inputPage_->setSizePolicy(QSizePolicy::Preferred, showInputPage ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    outputPage_->setSizePolicy(QSizePolicy::Preferred, (!showInputPage || isOutMask) ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    if (isTestCard) {
        stackWidget_->setCurrentIndex(2);
    } else if (isOutMask) {
        stackWidget_->setCurrentIndex(1);
    } else {
        stackWidget_->setCurrentIndex(isInput ? 0 : 1);
    }
    testcardPage_->setSizePolicy(QSizePolicy::Preferred,
        isTestCard ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    stackWidget_->updateGeometry();
    scrollArea_->updateGeometry();

    // Populate Input Values
    spinInX_->setValue(src->input.x);
    spinInY_->setValue(src->input.y);
    spinInWidth_->setValue(src->input.width);
    spinInHeight_->setValue(src->input.height);

    // Tampilkan/sembunyikan grup Crop-Rotation-Flip berdasarkan tipe source
    bool isFrame = IsFrameType(src->type);
    cropRotFlipWidget_->setVisible(!isFrame && !isTestCard && !isOutMask);
    if (frameMaskWidget_) {
        frameMaskWidget_->setVisible(isFrame);
        if (isFrame) {
            spinMaskLeft_->setValue(src->input.mask_left);
            spinMaskTop_->setValue(src->input.mask_top);
            spinMaskRight_->setValue(src->input.mask_right);
            spinMaskBottom_->setValue(src->input.mask_bottom);
            spinMaskFeather_->setValue(src->input.mask_feather);
            if (sliderMaskFeather_) {
                QSignalBlocker blocker(sliderMaskFeather_);
                sliderMaskFeather_->setValue(static_cast<int>(std::lround(src->input.mask_feather)));
            }
            chkMaskInvert_->setChecked(src->input.mask_invert);
        }
    }
    if (canvasFeedWidget_) {
        bool isCanvasSource = (src->type == SourceType::Canvas);
        canvasFeedWidget_->setVisible(isCanvasSource);
        if (isCanvasSource) {
            cbCanvasFeed_->setCurrentIndex(src->canvas_feed == CanvasFeed::Output ? 1 : 0);
        }
    }
    if (outputMaskWidget_) {
        outputMaskWidget_->setVisible(isOutMask);
        if (isOutMask) {
            MaskShape displayShape = src->output_mask.shape == MaskShape::Circle
                ? MaskShape::Circle : MaskShape::Rectangle;
            cbMaskShape_->setCurrentIndex(static_cast<int>(displayShape));
            spinOutMaskFeather_->setValue(src->output_mask.feather);
            if (sliderOutMaskFeather_) {
                QSignalBlocker blocker(sliderOutMaskFeather_);
                sliderOutMaskFeather_->setValue(static_cast<int>(std::lround(src->output_mask.feather)));
            }
            chkOutMaskInvert_->setChecked(src->output_mask.invert);
        }
    }

    // Output Masking memakai quad homography saja: subdivision mesh dan flip
    // output tidak berpengaruh, jadi sembunyikan properti tersebut.
    if (subdivBox_) subdivBox_->setVisible(!isOutMask);
    if (btnResetSubdiv_) btnResetSubdiv_->setVisible(!isOutMask);
    if (flipOutBox_) flipOutBox_->setVisible(!isOutMask);
    if (!isFrame) {
        spinInLeft_->setValue(src->input.crop_left);
        spinInTop_->setValue(src->input.crop_top);
        spinInRight_->setValue(src->input.crop_right);
        spinInBottom_->setValue(src->input.crop_bottom);
        spinInRotation_->setValue(src->input.rotation);
        btnFlipH_->setChecked(src->input.flip_h);
        btnFlipV_->setChecked(src->input.flip_v);
    }

    // Populate TestCard values
    if (isTestCard) {
        sliderTcBrightness_->setValue(std::clamp(src->testcard.brightness, 10, 90));
        spinTcCabinet_->setValue(src->testcard.cabinet_size > 0 ? src->testcard.cabinet_size : 64);
        chkTcChecker_->setChecked(src->testcard.draw_checker);
        chkTcCrosshair_->setChecked(src->testcard.draw_crosshair);
        chkTcCircle_->setChecked(src->testcard.draw_circle);
        chkTcShowLabel_->setChecked(src->testcard.show_label);
        sliderTcLabelScale_->setValue((int)(src->testcard.label_scale * 100));
        chkTcGradient_->setChecked(src->testcard.gradient_sweep);
        cbTcGradientScope_->setCurrentIndex(src->testcard.gradient_per_frame ? 1 : 0);
    }

    // Populate Output Values
    OutputEditMode mode = DisplayModel::Instance().GetEditMode();
    btnModeEditPoint_->setChecked(mode == OutputEditMode::EditPoint);
    btnModeTransform_->setChecked(mode == OutputEditMode::Transform);

    spinSubdivX_->setValue(src->output.subdivisionX > 0 ? src->output.subdivisionX : 1);
    spinSubdivY_->setValue(src->output.subdivisionY > 0 ? src->output.subdivisionY : 1);

    spinTL_X_->setValue(src->output.corners[0].x);
    spinTL_Y_->setValue(src->output.corners[0].y);
    spinTR_X_->setValue(src->output.corners[1].x);
    spinTR_Y_->setValue(src->output.corners[1].y);
    spinBR_X_->setValue(src->output.corners[2].x);
    spinBR_Y_->setValue(src->output.corners[2].y);
    spinBL_X_->setValue(src->output.corners[3].x);
    spinBL_Y_->setValue(src->output.corners[3].y);

    spinOutX_->setValue(src->output.pos_x);
    spinOutY_->setValue(src->output.pos_y);
    spinOutWidth_->setValue(src->output.width);
    spinOutHeight_->setValue(src->output.height);
    spinOutScaleX_->setValue(src->output.scale_x);
    spinOutScaleY_->setValue(src->output.scale_y);
    spinOutRotation_->setValue(src->output.rotation);
    btnOutFlipH_->setChecked(src->output.flip_h);
    btnOutFlipV_->setChecked(src->output.flip_v);

    updating_ = false;
}

void SourcesSettingsPanel::OnInputValuesChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    InputTransform in = src->input;
    in.x = static_cast<float>(spinInX_->value());
    in.y = static_cast<float>(spinInY_->value());
    in.width = static_cast<float>(spinInWidth_->value());
    in.height = static_cast<float>(spinInHeight_->value());

    // Crop/Rotation/Flip hanya untuk non-Frame source
    if (!IsFrameType(src->type)) {
        in.crop_left   = static_cast<float>(spinInLeft_->value());
        in.crop_top    = static_cast<float>(spinInTop_->value());
        in.crop_right  = static_cast<float>(spinInRight_->value());
        in.crop_bottom = static_cast<float>(spinInBottom_->value());
        in.rotation    = static_cast<float>(spinInRotation_->value());
        in.flip_h      = btnFlipH_->isChecked();
        in.flip_v      = btnFlipV_->isChecked();
    } else {
        // Frame masking
        in.mask_left   = static_cast<float>(spinMaskLeft_->value());
        in.mask_top    = static_cast<float>(spinMaskTop_->value());
        in.mask_right  = static_cast<float>(spinMaskRight_->value());
        in.mask_bottom = static_cast<float>(spinMaskBottom_->value());
        in.mask_feather = static_cast<float>(spinMaskFeather_->value());
        in.mask_invert = chkMaskInvert_->isChecked();
    }

    // Every input mutation (position, size, crop, rotation, flip, mask) is
    // recorded. Rapid edits of the same control are coalesced into one undo
    // entry so a single undo does not wipe the whole transform/mask.
    bool changed =
        std::fabs(in.x - src->input.x) > 0.01f ||
        std::fabs(in.y - src->input.y) > 0.01f ||
        std::fabs(in.width - src->input.width) > 0.01f ||
        std::fabs(in.height - src->input.height) > 0.01f ||
        std::fabs(in.crop_left - src->input.crop_left) > 0.01f ||
        std::fabs(in.crop_top - src->input.crop_top) > 0.01f ||
        std::fabs(in.crop_right - src->input.crop_right) > 0.01f ||
        std::fabs(in.crop_bottom - src->input.crop_bottom) > 0.01f ||
        std::fabs(in.rotation - src->input.rotation) > 0.01f ||
        (in.flip_h != src->input.flip_h) ||
        (in.flip_v != src->input.flip_v) ||
        std::fabs(in.mask_left - src->input.mask_left) > 0.01f ||
        std::fabs(in.mask_top - src->input.mask_top) > 0.01f ||
        std::fabs(in.mask_right - src->input.mask_right) > 0.01f ||
        std::fabs(in.mask_bottom - src->input.mask_bottom) > 0.01f ||
        std::fabs(in.mask_feather - src->input.mask_feather) > 0.01f ||
        (in.mask_invert != src->input.mask_invert);
    if (changed) {
        const bool isFrame = IsFrameType(src->type);
        const QString key = QString::fromStdString(src->id) + (isFrame ? ":mask" : ":input");
        PushUndoForEdit(key, isFrame ? "Mask Frame" : "Edit Input Transform");
    }

    DisplayModel::Instance().UpdateSourceInput(canvas->id, src->id, in);
}

void SourcesSettingsPanel::OnOutputCornerChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    OutputTransform out = src->output;
    out.corners[0].x = static_cast<float>(spinTL_X_->value());
    out.corners[0].y = static_cast<float>(spinTL_Y_->value());
    out.corners[1].x = static_cast<float>(spinTR_X_->value());
    out.corners[1].y = static_cast<float>(spinTR_Y_->value());
    out.corners[2].x = static_cast<float>(spinBR_X_->value());
    out.corners[2].y = static_cast<float>(spinBR_Y_->value());
    out.corners[3].x = static_cast<float>(spinBL_X_->value());
    out.corners[3].y = static_cast<float>(spinBL_Y_->value());

    bool changed = false;
    for (int i = 0; i < 4; ++i) {
        if (std::fabs(out.corners[i].x - src->output.corners[i].x) > 0.01f ||
            std::fabs(out.corners[i].y - src->output.corners[i].y) > 0.01f) {
            changed = true;
            break;
        }
    }
    if (changed) {
        PushUndoForEdit("oc:" + QString::fromStdString(src->id), "Edit Output Corners");
    }

    out.UpdateDerivedTransform();
    out.RebuildGridPoints();
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, out);
}

void SourcesSettingsPanel::OnOutputTransformChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    OutputTransform out = src->output;

    float newX = static_cast<float>(spinOutX_->value());
    float newY = static_cast<float>(spinOutY_->value());
    float newW = static_cast<float>(spinOutWidth_->value());
    float newH = static_cast<float>(spinOutHeight_->value());
    float newScaleX = static_cast<float>(spinOutScaleX_->value());
    float newScaleY = static_cast<float>(spinOutScaleY_->value());
    float newRot = static_cast<float>(spinOutRotation_->value());

    float minX = out.corners[0].x;
    float maxX = minX;
    float minY = out.corners[0].y;
    float maxY = minY;
    for (int i = 1; i < 4; ++i) {
        minX = std::min(minX, out.corners[i].x);
        maxX = std::max(maxX, out.corners[i].x);
        minY = std::min(minY, out.corners[i].y);
        maxY = std::max(maxY, out.corners[i].y);
    }
    float curW = std::max(1.0f, maxX - minX);
    float curH = std::max(1.0f, maxY - minY);

    float scaleFactorX = (std::fabs(newW - curW) > 0.01f && curW > 0.0f) ? (newW / curW) : (newScaleX / std::max(0.01f, out.scale_x));
    float scaleFactorY = (std::fabs(newH - curH) > 0.01f && curH > 0.0f) ? (newH / curH) : (newScaleY / std::max(0.01f, out.scale_y));

    for (int i = 0; i < 4; ++i) {
        out.corners[i].x = newX + (out.corners[i].x - minX) * scaleFactorX;
        out.corners[i].y = newY + (out.corners[i].y - minY) * scaleFactorY;
    }

    out.pos_x = newX;
    out.pos_y = newY;
    out.width = newW;
    out.height = newH;
    out.scale_x = newScaleX;
    out.scale_y = newScaleY;
    out.rotation = newRot;

    bool changed =
        std::fabs(out.pos_x - src->output.pos_x) > 0.01f ||
        std::fabs(out.pos_y - src->output.pos_y) > 0.01f ||
        std::fabs(out.width - src->output.width) > 0.01f ||
        std::fabs(out.height - src->output.height) > 0.01f ||
        std::fabs(out.scale_x - src->output.scale_x) > 0.01f ||
        std::fabs(out.scale_y - src->output.scale_y) > 0.01f ||
        std::fabs(out.rotation - src->output.rotation) > 0.01f;
    if (!changed) {
        for (int i = 0; i < 4; ++i) {
            if (std::fabs(out.corners[i].x - src->output.corners[i].x) > 0.01f ||
                std::fabs(out.corners[i].y - src->output.corners[i].y) > 0.01f) {
                changed = true;
                break;
            }
        }
    }
    if (changed) {
        PushUndoForEdit("ot:" + QString::fromStdString(src->id), "Edit Output Transform");
    }

    out.RebuildGridPoints();
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, out);
}

void SourcesSettingsPanel::OnSubdivChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    int newSx = spinSubdivX_->value();
    int newSy = spinSubdivY_->value();
    int oldSx = src->output.subdivisionX;
    int oldSy = src->output.subdivisionY;
    if (newSx == oldSx && newSy == oldSy) return;

    // Push undo BEFORE applying so each arrow-key step is independently undoable.
    DisplayModel::Instance().PushUndoState("Change Subdivision");

    // Arrow-key increment (delta<=1): interpolate. Typed jump (delta>1): full reset.
    int deltaSx = std::abs(newSx - oldSx);
    int deltaSy = std::abs(newSy - oldSy);
    bool isIncremental = (deltaSx + deltaSy > 0) && (deltaSx <= 1) && (deltaSy <= 1);

    // T4: make sure the grid matches the current subdivision before interpolating,
    // so a stale/foreign grid does not silently force a full grid reset.
    {
        int expCols = (oldSx < 1 ? 1 : oldSx) + 1;
        int expRows = (oldSy < 1 ? 1 : oldSy) + 1;
        if (static_cast<int>(src->output.grid_points.size()) != expCols * expRows) {
            src->output.RebuildGridPoints();
        }
    }

    if (isIncremental && src->output.TryInterpolateGridTo(newSx, newSy)) {
        // Grid interpolated, perspective preserved
    } else {
        src->output.subdivisionX = newSx;
        src->output.subdivisionY = newSy;
        src->output.subdivision  = newSx;
        src->output.RebuildGridPoints();
    }
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
}
void SourcesSettingsPanel::OnResetPerspective() {
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    DisplayModel::Instance().PushUndoState("Reset Perspective");
    src->output.ResetCorners(src->input.width, src->input.height, src->input.x, src->input.y);
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
    RefreshPanel();
}

void SourcesSettingsPanel::OnResetSubdivision() {
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;
    if (src->output.subdivisionX <= 1 && src->output.subdivisionY <= 1) return;

    // Re-derive the subdivision mesh from the current corners (default bilinear
    // positions), discarding manual grid-point edits while keeping the perspective
    // and the subdivision count.
    DisplayModel::Instance().PushUndoState("Reset Subdivision");
    src->output.RebuildGridPoints();
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
    RefreshPanel();
}

void SourcesSettingsPanel::OnOutputFlipChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    OutputTransform out = src->output;
    out.flip_h = btnOutFlipH_->isChecked();
    out.flip_v = btnOutFlipV_->isChecked();
    if (out.flip_h != src->output.flip_h || out.flip_v != src->output.flip_v) {
        PushUndoForEdit("of:" + QString::fromStdString(src->id), "Edit Output Flip");
    }
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, out);
}

} // namespace AeriaDisplay
