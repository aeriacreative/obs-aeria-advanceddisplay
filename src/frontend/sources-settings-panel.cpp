#include "sources-settings-panel.hpp"
#include "core/display-model.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>

namespace AeriaDisplay {

SourcesSettingsPanel::SourcesSettingsPanel(QWidget* parent) : QWidget(parent) {
    SetupUI();
    RefreshPanel();

    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, &SourcesSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::SourceTransformChanged, this, &SourcesSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::TabChanged, this, &SourcesSettingsPanel::RefreshPanel);
    connect(&DisplayModel::Instance(), &DisplayModel::EditModeChanged, this, &SourcesSettingsPanel::RefreshPanel);
}

void SourcesSettingsPanel::SetupUI() {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 6, 6, 6);
    mainLayout->setSpacing(6);

    // Title Header
    titleLabel_ = new QLabel("Sources Settings", this);
    titleLabel_->setStyleSheet("font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; color: #FFF; background: #181B24; padding: 4px 6px; border: 1px solid #363E52; border-radius: 2px;");
    mainLayout->addWidget(titleLabel_);

    // Subtitle
    subTitleLabel_ = new QLabel("Settings for FRAME 1", this);
    subTitleLabel_->setStyleSheet("font-family: 'Segoe UI', sans-serif; font-size: 10px; color: #7C88A1; padding: 0 4px;");
    mainLayout->addWidget(subTitleLabel_);

    // Stacked widget for Input vs Output page
    stackWidget_ = new QStackedWidget(this);
    SetupInputPage();
    SetupOutputPage();
    mainLayout->addWidget(stackWidget_, 1);
}

static QDoubleSpinBox* CreateCoordSpinBox(QWidget* parent) {
    auto* sp = new QDoubleSpinBox(parent);
    sp->setRange(-10000.0, 20000.0);
    sp->setDecimals(2);
    sp->setSingleStep(1.0);
    sp->setStyleSheet("QDoubleSpinBox { background: #1C202A; color: #00D2FF; border: 1px solid #363E52; border-radius: 2px; padding: 2px 4px; font-size: 10px; font-weight: bold; }");
    return sp;
}

void SourcesSettingsPanel::SetupInputPage() {
    inputPage_ = new QWidget(this);
    auto* grid = new QGridLayout(inputPage_);
    grid->setContentsMargins(0, 4, 0, 0);
    grid->setSpacing(5);

    auto addRow = [&](int row, const QString& label, QDoubleSpinBox*& sp) {
        auto* lbl = new QLabel(label, inputPage_);
        lbl->setStyleSheet("color: #E0E0E0; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold;");
        grid->addWidget(lbl, row, 0);
        sp = CreateCoordSpinBox(inputPage_);
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnInputValuesChanged);
        grid->addWidget(sp, row, 1);
    };

    addRow(0, "X:", spinInX_);
    addRow(1, "Y:", spinInY_);
    addRow(2, "Left (Crop):", spinInLeft_);
    addRow(3, "Top (Crop):", spinInTop_);
    addRow(4, "Width:", spinInWidth_);
    addRow(5, "Height:", spinInHeight_);
    addRow(6, "Rotation:", spinInRotation_);
    spinInRotation_->setRange(-360.0, 360.0);
    spinInRotation_->setSuffix("°");

    // Flip Buttons
    auto* lblFlip = new QLabel("Flip:", inputPage_);
    lblFlip->setStyleSheet("color: #E0E0E0; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold;");
    grid->addWidget(lblFlip, 7, 0);

    auto* flipBox = new QWidget(inputPage_);
    auto* flipLayout = new QHBoxLayout(flipBox);
    flipLayout->setContentsMargins(0, 0, 0, 0);
    flipLayout->setSpacing(4);

    btnFlipH_ = new QPushButton("⇋ H", flipBox);
    btnFlipH_->setCheckable(true);
    btnFlipH_->setCursor(Qt::PointingHandCursor);
    btnFlipH_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 3px 8px; font-size: 10px; font-weight: bold; } QPushButton:checked { background: #00D2FF; color: #000; }");
    connect(btnFlipH_, &QPushButton::toggled, this, &SourcesSettingsPanel::OnInputValuesChanged);
    flipLayout->addWidget(btnFlipH_);

    btnFlipV_ = new QPushButton("⇅ V", flipBox);
    btnFlipV_->setCheckable(true);
    btnFlipV_->setCursor(Qt::PointingHandCursor);
    btnFlipV_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 3px 8px; font-size: 10px; font-weight: bold; } QPushButton:checked { background: #00D2FF; color: #000; }");
    connect(btnFlipV_, &QPushButton::toggled, this, &SourcesSettingsPanel::OnInputValuesChanged);
    flipLayout->addWidget(btnFlipV_);

    grid->addWidget(flipBox, 7, 1);
    grid->setRowStretch(8, 1);

    stackWidget_->addWidget(inputPage_);
}

void SourcesSettingsPanel::SetupOutputPage() {
    outputPage_ = new QWidget(this);
    auto* layout = new QVBoxLayout(outputPage_);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(6);

    // Mode Toggle Buttons
    auto* modeBox = new QWidget(outputPage_);
    auto* modeLayout = new QHBoxLayout(modeBox);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(4);

    btnModeEditPoint_ = new QPushButton("Edit point", modeBox);
    btnModeEditPoint_->setCheckable(true);
    btnModeEditPoint_->setCursor(Qt::PointingHandCursor);
    btnModeEditPoint_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 4px; font-size: 10px; font-weight: bold; } QPushButton:checked { background: #00D2FF; color: #000; }");
    connect(btnModeEditPoint_, &QPushButton::clicked, this, [this]() {
        DisplayModel::Instance().SetEditMode(OutputEditMode::EditPoint);
    });
    modeLayout->addWidget(btnModeEditPoint_);

    btnModeTransform_ = new QPushButton("Transform", modeBox);
    btnModeTransform_->setCheckable(true);
    btnModeTransform_->setCursor(Qt::PointingHandCursor);
    btnModeTransform_->setStyleSheet("QPushButton { background: #1C202A; color: #FFF; border: 1px solid #363E52; border-radius: 2px; padding: 4px; font-size: 10px; font-weight: bold; } QPushButton:checked { background: #00D2FF; color: #000; }");
    connect(btnModeTransform_, &QPushButton::clicked, this, [this]() {
        DisplayModel::Instance().SetEditMode(OutputEditMode::Transform);
    });
    modeLayout->addWidget(btnModeTransform_);
    layout->addWidget(modeBox);

    // Subdivision Grid Selector
    auto* subGridBox = new QWidget(outputPage_);
    auto* subGridLayout = new QHBoxLayout(subGridBox);
    subGridLayout->setContentsMargins(0, 0, 0, 0);
    auto* lblSub = new QLabel("Subdivision:", subGridBox);
    lblSub->setStyleSheet("color: #E0E0E0; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold;");
    subGridLayout->addWidget(lblSub);

    comboSubdivision_ = new QComboBox(subGridBox);
    comboSubdivision_->setStyleSheet("QComboBox { background: #1C202A; color: #00D2FF; border: 1px solid #363E52; border-radius: 2px; padding: 2px 6px; font-size: 10px; font-weight: bold; }");
    comboSubdivision_->addItem("1x1 (4 corners)", 1);
    comboSubdivision_->addItem("2x2 (9 points)", 2);
    comboSubdivision_->addItem("3x3 (16 points)", 3);
    comboSubdivision_->addItem("4x4 (25 points)", 4);
    connect(comboSubdivision_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SourcesSettingsPanel::OnSubdivisionChanged);
    subGridLayout->addWidget(comboSubdivision_, 1);
    layout->addWidget(subGridBox);

    // 4 Corner Pins
    auto* cornersBox = new QWidget(outputPage_);
    auto* cornersGrid = new QGridLayout(cornersBox);
    cornersGrid->setContentsMargins(0, 0, 0, 0);
    cornersGrid->setSpacing(4);

    auto addCornerRow = [&](int row, const QString& label, QDoubleSpinBox*& spX, QDoubleSpinBox*& spY) {
        auto* lbl = new QLabel(label, cornersBox);
        lbl->setStyleSheet("color: #A0A0A0; font-family: 'Segoe UI', sans-serif; font-size: 9px; font-weight: bold;");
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
    btnResetWarp_ = new QPushButton("Reset Perspective", outputPage_);
    btnResetWarp_->setCursor(Qt::PointingHandCursor);
    btnResetWarp_->setStyleSheet("QPushButton { background: #1C202A; color: #FF80BF; border: 1px solid #363E52; border-radius: 2px; padding: 3px; font-size: 10px; font-weight: bold; } QPushButton:hover { background: #282E3C; border-color: #FF80BF; }");
    connect(btnResetWarp_, &QPushButton::clicked, this, &SourcesSettingsPanel::OnResetPerspective);
    layout->addWidget(btnResetWarp_);

    // Output Transform Grid (Pos X, Pos Y, Scale, Rotation)
    auto* trGrid = new QGridLayout();
    trGrid->setContentsMargins(0, 0, 0, 0);
    trGrid->setSpacing(4);

    auto addTrRow = [&](int row, const QString& label, QDoubleSpinBox*& sp) {
        auto* lbl = new QLabel(label, outputPage_);
        lbl->setStyleSheet("color: #E0E0E0; font-family: 'Segoe UI', sans-serif; font-size: 10px; font-weight: bold;");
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

    layout->addLayout(trGrid);
    layout->addStretch(1);

    stackWidget_->addWidget(outputPage_);
}

void SourcesSettingsPanel::RefreshPanel() {
    updating_ = true;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    if (!src) {
        subTitleLabel_->setText("No item selected");
        inputPage_->setEnabled(false);
        outputPage_->setEnabled(false);
        updating_ = false;
        return;
    }

    inputPage_->setEnabled(true);
    outputPage_->setEnabled(true);
    subTitleLabel_->setText(QString("Settings for %1").arg(QString::fromStdString(src->name)));

    // Sync Page with Tab
    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();
    stackWidget_->setCurrentIndex(activeTab == CanvasViewTab::Input ? 0 : 1);

    // Populate Input Values
    spinInX_->setValue(src->input.x);
    spinInY_->setValue(src->input.y);
    spinInLeft_->setValue(src->input.crop_left);
    spinInTop_->setValue(src->input.crop_top);
    spinInWidth_->setValue(src->input.width);
    spinInHeight_->setValue(src->input.height);
    spinInRotation_->setValue(src->input.rotation);
    btnFlipH_->setChecked(src->input.flip_h);
    btnFlipV_->setChecked(src->input.flip_v);

    // Populate Output Values
    OutputEditMode mode = DisplayModel::Instance().GetEditMode();
    btnModeEditPoint_->setChecked(mode == OutputEditMode::EditPoint);
    btnModeTransform_->setChecked(mode == OutputEditMode::Transform);

    int subIdx = comboSubdivision_->findData(src->output.subdivision);
    if (subIdx >= 0) comboSubdivision_->setCurrentIndex(subIdx);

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

    updating_ = false;
}

void SourcesSettingsPanel::OnInputValuesChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas) return;

    InputTransform in = src->input;
    in.x = static_cast<float>(spinInX_->value());
    in.y = static_cast<float>(spinInY_->value());
    in.crop_left = static_cast<float>(spinInLeft_->value());
    in.crop_top = static_cast<float>(spinInTop_->value());
    in.width = static_cast<float>(spinInWidth_->value());
    in.height = static_cast<float>(spinInHeight_->value());
    in.rotation = static_cast<float>(spinInRotation_->value());
    in.flip_h = btnFlipH_->isChecked();
    in.flip_v = btnFlipV_->isChecked();

    DisplayModel::Instance().UpdateSourceInput(canvas->id, src->id, in);
}

void SourcesSettingsPanel::OnOutputCornerChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas) return;

    OutputTransform out = src->output;
    out.corners[0].x = static_cast<float>(spinTL_X_->value());
    out.corners[0].y = static_cast<float>(spinTL_Y_->value());
    out.corners[1].x = static_cast<float>(spinTR_X_->value());
    out.corners[1].y = static_cast<float>(spinTR_Y_->value());
    out.corners[2].x = static_cast<float>(spinBR_X_->value());
    out.corners[2].y = static_cast<float>(spinBR_Y_->value());
    out.corners[3].x = static_cast<float>(spinBL_X_->value());
    out.corners[3].y = static_cast<float>(spinBL_Y_->value());

    out.RebuildGridPoints();
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, out);
}

void SourcesSettingsPanel::OnOutputTransformChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas) return;

    OutputTransform out = src->output;

    float newX = static_cast<float>(spinOutX_->value());
    float newY = static_cast<float>(spinOutY_->value());
    float newW = static_cast<float>(spinOutWidth_->value());
    float newH = static_cast<float>(spinOutHeight_->value());
    float newScaleX = static_cast<float>(spinOutScaleX_->value());
    float newScaleY = static_cast<float>(spinOutScaleY_->value());
    float newRot = static_cast<float>(spinOutRotation_->value());

    // Current bounding box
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

    out.RebuildGridPoints();
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, out);
}

void SourcesSettingsPanel::OnSubdivisionChanged(int index) {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas) return;

    int sub = comboSubdivision_->itemData(index).toInt();
    if (sub >= 1) {
        src->output.subdivision = sub;
        src->output.RebuildGridPoints();
        DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
    }
}

void SourcesSettingsPanel::OnResetPerspective() {
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas) return;

    src->output.ResetCorners(src->input.width, src->input.height, src->input.x, src->input.y);
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
    RefreshPanel();
}

} // namespace AeriaDisplay
