#include "sources-settings-panel.hpp"
#include "core/display-model.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <algorithm>
#include <cmath>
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
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 4, 6, 6);
    mainLayout->setSpacing(6);

    titleLabel_ = CreateSectionTitleLabel("Sources Settings", this);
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
    SetupInputPage();
    SetupOutputPage();
    scrollArea_->setWidget(stackWidget_);
    mainLayout->addWidget(scrollArea_, 1);
}

static QDoubleSpinBox* CreateCoordSpinBox(QWidget* parent, double minVal = -10000.0, double maxVal = 20000.0) {
    auto* sp = new QDoubleSpinBox(parent);
    sp->setRange(minVal, maxVal);
    sp->setDecimals(2);
    sp->setSingleStep(1.0);
    sp->setFixedHeight(24);
    sp->setMinimumWidth(72);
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
        lbl->setMinimumWidth(82);
        grid->addWidget(lbl, row, 0);
        sp = CreateCoordSpinBox(inputPage_, minVal);
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &SourcesSettingsPanel::OnInputValuesChanged);
        grid->addWidget(sp, row, 1);
    };

    addRow(0, "X:", spinInX_);
    addRow(1, "Y:", spinInY_);
    addRow(2, "Width:", spinInWidth_, 1.0);
    addRow(3, "Height:", spinInHeight_, 1.0);
    addRow(4, "Left (Crop):", spinInLeft_, 0.0);
    addRow(5, "Top (Crop):", spinInTop_, 0.0);
    addRow(6, "Right (Crop):", spinInRight_, 0.0);
    addRow(7, "Bottom (Crop):", spinInBottom_, 0.0);
    addRow(8, "Rotation:", spinInRotation_, -360.0);
    spinInRotation_->setRange(-360.0, 360.0);
    spinInRotation_->setSuffix("°");

    // Flip Buttons
    auto* lblFlip = new QLabel("Flip:", inputPage_);
    lblFlip->setMinimumWidth(82);
    grid->addWidget(lblFlip, 9, 0);

    auto* flipBox = new QWidget(inputPage_);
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

    grid->addWidget(flipBox, 9, 1);
    grid->setRowStretch(10, 1);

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

    // Subdivision Grid Selector
    auto* subGridBox = new QWidget(outputPage_);
    auto* subGridLayout = new QHBoxLayout(subGridBox);
    subGridLayout->setContentsMargins(0, 0, 0, 0);
    subGridLayout->setSpacing(6);
    auto* lblSub = new QLabel("Subdivision:", subGridBox);
    subGridLayout->addWidget(lblSub);

    comboSubdivision_ = new QComboBox(subGridBox);
    comboSubdivision_->setFixedHeight(24);
    comboSubdivision_->addItem("1x1 (4 corners)",   QVariant::fromValue<int>(0x0101)); // X=1,Y=1
    comboSubdivision_->addItem("2x2 (9 points)",    QVariant::fromValue<int>(0x0202)); // X=2,Y=2
    comboSubdivision_->addItem("3x3 (16 points)",   QVariant::fromValue<int>(0x0303)); // X=3,Y=3
    comboSubdivision_->addItem("4x4 (25 points)",   QVariant::fromValue<int>(0x0404)); // X=4,Y=4
    comboSubdivision_->addItem("Custom...",          QVariant::fromValue<int>(0x0000)); // sentinel
    connect(comboSubdivision_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &SourcesSettingsPanel::OnSubdivisionChanged);
    subGridLayout->addWidget(comboSubdivision_, 1);
    layout->addWidget(subGridBox);

    // Custom X/Y spinboxes — hidden by default
    customSubdivBox_ = new QWidget(outputPage_);
    auto* customLayout = new QGridLayout(customSubdivBox_);
    customLayout->setContentsMargins(0, 0, 0, 0);
    customLayout->setHorizontalSpacing(6);
    customLayout->setVerticalSpacing(4);
    customLayout->setColumnStretch(1, 1);

    auto* lblX = new QLabel("X (cols):", customSubdivBox_);
    lblX->setMinimumWidth(68);
    spinSubdivX_ = new QSpinBox(customSubdivBox_);
    spinSubdivX_->setRange(1, 32);
    spinSubdivX_->setValue(1);
    spinSubdivX_->setFixedHeight(24);
    spinSubdivX_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(spinSubdivX_, QOverload<int>::of(&QSpinBox::valueChanged), this, &SourcesSettingsPanel::OnCustomSubdivChanged);
    customLayout->addWidget(lblX, 0, 0);
    customLayout->addWidget(spinSubdivX_, 0, 1);

    auto* lblY = new QLabel("Y (rows):", customSubdivBox_);
    lblY->setMinimumWidth(68);
    spinSubdivY_ = new QSpinBox(customSubdivBox_);
    spinSubdivY_->setRange(1, 32);
    spinSubdivY_->setValue(1);
    spinSubdivY_->setFixedHeight(24);
    spinSubdivY_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(spinSubdivY_, QOverload<int>::of(&QSpinBox::valueChanged), this, &SourcesSettingsPanel::OnCustomSubdivChanged);
    customLayout->addWidget(lblY, 1, 0);
    customLayout->addWidget(spinSubdivY_, 1, 1);

    customSubdivBox_->setVisible(false);
    layout->addWidget(customSubdivBox_);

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
    btnResetWarp_ = new QPushButton("Reset Perspective", outputPage_);
    btnResetWarp_->setFixedHeight(26);
    btnResetWarp_->setCursor(Qt::PointingHandCursor);
    connect(btnResetWarp_, &QPushButton::clicked, this, &SourcesSettingsPanel::OnResetPerspective);
    layout->addWidget(btnResetWarp_);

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
    inputPage_->setSizePolicy(QSizePolicy::Preferred, isInput ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    outputPage_->setSizePolicy(QSizePolicy::Preferred, isInput ? QSizePolicy::Ignored : QSizePolicy::Preferred);
    stackWidget_->setCurrentIndex(isInput ? 0 : 1);
    stackWidget_->updateGeometry();
    scrollArea_->updateGeometry();

    // Populate Input Values
    spinInX_->setValue(src->input.x);
    spinInY_->setValue(src->input.y);
    spinInWidth_->setValue(src->input.width);
    spinInHeight_->setValue(src->input.height);
    spinInLeft_->setValue(src->input.crop_left);
    spinInTop_->setValue(src->input.crop_top);
    spinInRight_->setValue(src->input.crop_right);
    spinInBottom_->setValue(src->input.crop_bottom);
    spinInRotation_->setValue(src->input.rotation);
    btnFlipH_->setChecked(src->input.flip_h);
    btnFlipV_->setChecked(src->input.flip_v);

    // Populate Output Values
    OutputEditMode mode = DisplayModel::Instance().GetEditMode();
    btnModeEditPoint_->setChecked(mode == OutputEditMode::EditPoint);
    btnModeTransform_->setChecked(mode == OutputEditMode::Transform);

    // Determine preset vs Custom for subdivisionX/Y
    {
        int sx = src->output.subdivisionX;
        int sy = src->output.subdivisionY;
        bool isCustom = (sx != sy) || sx < 1 || sx > 4;
        int packed = isCustom ? 0x0000 : ((sx << 8) | sy);
        int idx = comboSubdivision_->findData(packed);
        if (idx < 0) { idx = comboSubdivision_->findData(0x0000); isCustom = true; }
        comboSubdivision_->setCurrentIndex(idx >= 0 ? idx : 0);
        customSubdivBox_->setVisible(isCustom);
        spinSubdivX_->setValue(sx > 0 ? sx : 1);
        spinSubdivY_->setValue(sy > 0 ? sy : 1);
    }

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
    if (!src || !canvas || src->locked) return;

    InputTransform in = src->input;
    in.x = static_cast<float>(spinInX_->value());
    in.y = static_cast<float>(spinInY_->value());
    in.width = static_cast<float>(spinInWidth_->value());
    in.height = static_cast<float>(spinInHeight_->value());
    in.crop_left = static_cast<float>(spinInLeft_->value());
    in.crop_top = static_cast<float>(spinInTop_->value());
    in.crop_right = static_cast<float>(spinInRight_->value());
    in.crop_bottom = static_cast<float>(spinInBottom_->value());
    in.rotation = static_cast<float>(spinInRotation_->value());
    in.flip_h = btnFlipH_->isChecked();
    in.flip_v = btnFlipV_->isChecked();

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

    out.RebuildGridPoints();
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, out);
}

void SourcesSettingsPanel::OnSubdivisionChanged(int index) {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    int packed = comboSubdivision_->itemData(index).toInt();
    bool isCustom = (packed == 0x0000);
    customSubdivBox_->setVisible(isCustom);

    if (!isCustom) {
        int sx = (packed >> 8) & 0xFF;
        int sy = packed & 0xFF;
        updating_ = true;
        spinSubdivX_->setValue(sx);
        spinSubdivY_->setValue(sy);
        updating_ = false;
        src->output.subdivisionX = sx;
        src->output.subdivisionY = sy;
        src->output.subdivision  = sx; // legacy
        src->output.RebuildGridPoints();
        DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
    }
}

void SourcesSettingsPanel::OnCustomSubdivChanged() {
    if (updating_) return;
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    int sx = spinSubdivX_->value();
    int sy = spinSubdivY_->value();
    src->output.subdivisionX = sx;
    src->output.subdivisionY = sy;
    src->output.subdivision  = sx; // legacy
    src->output.RebuildGridPoints();
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
}

void SourcesSettingsPanel::OnResetPerspective() {
    auto* src = DisplayModel::Instance().GetSelectedSource();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!src || !canvas || src->locked) return;

    src->output.ResetCorners(src->input.width, src->input.height, src->input.x, src->input.y);
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, src->id, src->output);
    RefreshPanel();
}

} // namespace AeriaDisplay
