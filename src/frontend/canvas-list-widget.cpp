#include "canvas-list-widget.hpp"
#include "core/display-model.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>

namespace AeriaDisplay {

CanvasListWidget::CanvasListWidget(QWidget* parent) : QWidget(parent) {
    SetupUI();
    RefreshList();

    connect(&DisplayModel::Instance(), &DisplayModel::CanvasListChanged, this, &CanvasListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, &CanvasListWidget::RefreshList);
}

void CanvasListWidget::SetupUI() {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 6, 6, 6);
    mainLayout->setSpacing(4);

    // Title Header
    titleLabel_ = new QLabel("Virtual Canvas", this);
    titleLabel_->setStyleSheet("font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; color: #FFF; background: #181B24; padding: 4px 6px; border: 1px solid #363E52; border-radius: 2px;");
    mainLayout->addWidget(titleLabel_);

    // List Widget
    listWidget_ = new QListWidget(this);
    listWidget_->setStyleSheet(
        "QListWidget { background: #1C202A; color: #E0E0E0; border: 1px solid #363E52; border-radius: 2px; font-family: 'Segoe UI', sans-serif; font-size: 11px; padding: 2px; }"
        "QListWidget::item { padding: 4px 8px; border-radius: 2px; margin-bottom: 2px; }"
        "QListWidget::item:hover { background: #282E3C; }"
        "QListWidget::item:selected { background: #00D2FF; color: #000; font-weight: bold; }"
    );
    connect(listWidget_, &QListWidget::itemSelectionChanged, this, &CanvasListWidget::OnItemSelectionChanged);
    connect(listWidget_, &QListWidget::itemDoubleClicked, this, &CanvasListWidget::OnItemDoubleClicked);
    mainLayout->addWidget(listWidget_, 1);

    // Bottom Action Bar (+, trash, up, down)
    auto* bottomBar = new QWidget(this);
    auto* bottomLayout = new QHBoxLayout(bottomBar);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(4);

    btnAdd_ = new MiniIconButton(MiniIconButton::IconType::Add, this);
    btnAdd_->setToolTip("Add Virtual Canvas");
    connect(btnAdd_, &QPushButton::clicked, this, &CanvasListWidget::OnAddCanvas);
    bottomLayout->addWidget(btnAdd_);

    btnDelete_ = new MiniIconButton(MiniIconButton::IconType::Delete, this);
    btnDelete_->setToolTip("Delete Selected Canvas");
    connect(btnDelete_, &QPushButton::clicked, this, &CanvasListWidget::OnDeleteCanvas);
    bottomLayout->addWidget(btnDelete_);

    btnUp_ = new MiniIconButton(MiniIconButton::IconType::Up, this);
    btnUp_->setToolTip("Move Canvas Up");
    connect(btnUp_, &QPushButton::clicked, this, &CanvasListWidget::OnMoveUp);
    bottomLayout->addWidget(btnUp_);

    btnDown_ = new MiniIconButton(MiniIconButton::IconType::Down, this);
    btnDown_->setToolTip("Move Canvas Down");
    connect(btnDown_, &QPushButton::clicked, this, &CanvasListWidget::OnMoveDown);
    bottomLayout->addWidget(btnDown_);

    bottomLayout->addStretch(1);
    mainLayout->addWidget(bottomBar);
}

void CanvasListWidget::RefreshList() {
    updating_ = true;
    listWidget_->clear();

    const auto& config = DisplayModel::Instance().GetConfig();
    int selectRow = -1;

    for (size_t i = 0; i < config.canvases.size(); ++i) {
        const auto& c = config.canvases[i];
        auto* item = new QListWidgetItem(QString::fromStdString(c.name), listWidget_);
        item->setData(Qt::UserRole, QString::fromStdString(c.id));
        if (c.id == config.active_canvas_id) {
            selectRow = static_cast<int>(i);
        }
    }

    if (selectRow >= 0 && selectRow < listWidget_->count()) {
        listWidget_->setCurrentRow(selectRow);
    }
    updating_ = false;
}

void CanvasListWidget::OnItemSelectionChanged() {
    if (updating_) return;
    auto* item = listWidget_->currentItem();
    if (item) {
        std::string cid = item->data(Qt::UserRole).toString().toStdString();
        DisplayModel::Instance().SetActiveCanvas(cid);
    }
}

void CanvasListWidget::OnItemDoubleClicked(QListWidgetItem* item) {
    if (!item) return;
    std::string cid = item->data(Qt::UserRole).toString().toStdString();
    auto* canvas = DisplayModel::Instance().GetCanvasById(cid);
    if (!canvas) return;

    bool ok = false;
    QString newName = QInputDialog::getText(this, "Rename Canvas", "Canvas Name:",
                                           QLineEdit::Normal, QString::fromStdString(canvas->name), &ok);
    if (ok && !newName.trimmed().isEmpty()) {
        canvas->name = newName.trimmed().toStdString();
        item->setText(newName.trimmed());
        emit DisplayModel::Instance().CanvasListChanged();
    }
}

void CanvasListWidget::OnAddCanvas() {
    bool ok = false;
    QString name = QInputDialog::getText(this, "New Virtual Canvas", "Enter canvas name:",
                                       QLineEdit::Normal, "Canvas Baru", &ok);
    if (ok && !name.trimmed().isEmpty()) {
        DisplayModel::Instance().AddCanvas(name.trimmed().toStdString());
    }
}

void CanvasListWidget::OnDeleteCanvas() {
    auto* item = listWidget_->currentItem();
    if (!item) return;
    std::string cid = item->data(Qt::UserRole).toString().toStdString();
    DisplayModel::Instance().RemoveCanvas(cid);
}

void CanvasListWidget::OnMoveUp() {
    auto* item = listWidget_->currentItem();
    if (!item) return;
    std::string cid = item->data(Qt::UserRole).toString().toStdString();
    DisplayModel::Instance().MoveCanvas(cid, -1);
}

void CanvasListWidget::OnMoveDown() {
    auto* item = listWidget_->currentItem();
    if (!item) return;
    std::string cid = item->data(Qt::UserRole).toString().toStdString();
    DisplayModel::Instance().MoveCanvas(cid, 1);
}

} // namespace AeriaDisplay
