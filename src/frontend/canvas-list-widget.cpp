#include "canvas-list-widget.hpp"
#include "core/display-model.hpp"
#include <obs-module.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QMenu>
#include <QShortcut>
#include <QKeySequence>
#include <QDropEvent>
#include <QDrag>
#include <QMimeData>
#include <QTimer>
#include <functional>

namespace AeriaDisplay {

namespace {

class ReorderableCanvasListWidget : public QListWidget {
public:
    std::function<void(int fromRow, int toRow)> onReorder;

    explicit ReorderableCanvasListWidget(QWidget* parent = nullptr) : QListWidget(parent) {}

protected:
    void startDrag(Qt::DropActions) override {
        // Lihat catatan di sources-list-widget.cpp: drag dijalankan manual
        // agar clearOrRemove() tidak menghapus baris asal setelah drop.
        QModelIndexList indexes = selectedIndexes();
        if (indexes.isEmpty()) return;
        QMimeData* data = model()->mimeData(indexes);
        if (!data) return;
        QDrag* drag = new QDrag(this);
        drag->setMimeData(data);
        QRect rect = visualRect(indexes.first());
        if (rect.isValid()) {
            QPixmap pixmap = viewport()->grab(rect);
            if (!pixmap.isNull()) {
                drag->setPixmap(pixmap);
                drag->setHotSpot(QPoint(pixmap.width() / 2, pixmap.height() / 2));
            }
        }
        drag->exec(Qt::MoveAction, Qt::MoveAction);
    }

    void dropEvent(QDropEvent* event) override {
        if (!onReorder || event->source() != this) {
            event->ignore();
            return;
        }
        int from = currentRow();
        int to = count();
        QModelIndex idx = indexAt(event->position().toPoint());
        if (idx.isValid()) {
            QRect r = visualRect(idx);
            to = idx.row();
            if (event->position().y() > r.center().y()) ++to;
        }
        event->acceptProposedAction();
        stopAutoScroll();
        setState(NoState);
        viewport()->update();
        if (from >= 0 && from != to) {
            auto reorder = onReorder;
            QTimer::singleShot(0, this, [reorder, from, to]() { reorder(from, to); });
        }
    }
};

} // namespace

CanvasListWidget::CanvasListWidget(QWidget* parent) : QWidget(parent) {
    SetupUI();
    SetupShortcuts();
    RefreshList();

    connect(&DisplayModel::Instance(), &DisplayModel::CanvasListChanged, this, &CanvasListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, &CanvasListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::ConfigChanged, this, &CanvasListWidget::RefreshList);
}

void CanvasListWidget::SetupUI() {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 6, 6, 6);
    mainLayout->setSpacing(4);

    // Title Header
    titleLabel_ = CreateSectionTitleLabel(obs_module_text("VirtualCanvas"), this);
    mainLayout->addWidget(titleLabel_);

    // List Widget (inherits active OBS theme)
    auto* reorderList = new ReorderableCanvasListWidget(this);
    listWidget_ = reorderList;
    listWidget_->setDragDropMode(QAbstractItemView::InternalMove);
    listWidget_->setDefaultDropAction(Qt::MoveAction);
    listWidget_->setDropIndicatorShown(true);
    listWidget_->setDragEnabled(true);
    listWidget_->setAcceptDrops(true);
    listWidget_->setContextMenuPolicy(Qt::CustomContextMenu);
    reorderList->onReorder = [this](int from, int to) {
        if (from < 0 || from >= listWidget_->count()) return;
        auto* it = listWidget_->item(from);
        if (!it) return;
        std::string cid = it->data(Qt::UserRole).toString().toStdString();
        DisplayModel::Instance().MoveCanvasToIndex(cid, to);
    };
    connect(listWidget_, &QListWidget::itemSelectionChanged, this, &CanvasListWidget::OnItemSelectionChanged);
    connect(listWidget_, &QListWidget::itemDoubleClicked, this, &CanvasListWidget::OnItemDoubleClicked);
    connect(listWidget_, &QListWidget::customContextMenuRequested, this, &CanvasListWidget::OnContextMenu);
    mainLayout->addWidget(listWidget_, 1);

    // Bottom Action Bar (+, trash, up, down)
    auto* bottomBar = new QWidget(this);
    bottomBar->setFixedHeight(28);
    auto* bottomLayout = new QHBoxLayout(bottomBar);
    bottomLayout->setContentsMargins(0, 1, 0, 1);
    bottomLayout->setSpacing(4);

    btnAdd_ = new MiniIconButton(MiniIconButton::IconType::Add, bottomBar);
    btnAdd_->setToolTip("Add Virtual Canvas");
    connect(btnAdd_, &QAbstractButton::clicked, this, &CanvasListWidget::OnAddCanvas);
    bottomLayout->addWidget(btnAdd_);

    btnDelete_ = new MiniIconButton(MiniIconButton::IconType::Delete, bottomBar);
    btnDelete_->setToolTip("Delete Selected Canvas");
    connect(btnDelete_, &QAbstractButton::clicked, this, &CanvasListWidget::OnDeleteCanvas);
    bottomLayout->addWidget(btnDelete_);

    btnUp_ = new MiniIconButton(MiniIconButton::IconType::Up, bottomBar);
    btnUp_->setToolTip("Move Canvas Up");
    connect(btnUp_, &QAbstractButton::clicked, this, &CanvasListWidget::OnMoveUp);
    bottomLayout->addWidget(btnUp_);

    btnDown_ = new MiniIconButton(MiniIconButton::IconType::Down, bottomBar);
    btnDown_->setToolTip("Move Canvas Down");
    connect(btnDown_, &QAbstractButton::clicked, this, &CanvasListWidget::OnMoveDown);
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
        item->setSizeHint(QSize(0, 26));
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

void CanvasListWidget::SetupShortcuts() {
    auto bindKey = [this](const QKeySequence& seq, auto slot) {
        auto* sc = new QShortcut(seq, listWidget_);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, slot);
    };
    bindKey(QKeySequence(Qt::Key_F2), &CanvasListWidget::OnRenameCanvas);
    bindKey(QKeySequence(Qt::Key_Delete), &CanvasListWidget::OnDeleteCanvas);
    bindKey(QKeySequence(QKeySequence::Copy), &CanvasListWidget::OnCopyCanvas);
    bindKey(QKeySequence(QKeySequence::Paste), &CanvasListWidget::OnPasteCanvas);
    bindKey(QKeySequence("Ctrl+D"), &CanvasListWidget::OnDuplicateCanvas);
}

void CanvasListWidget::OnItemDoubleClicked(QListWidgetItem* item) {
    if (!item) return;
    listWidget_->setCurrentItem(item);
    OnRenameCanvas();
}

void CanvasListWidget::OnRenameCanvas() {
    auto* item = listWidget_->currentItem();
    if (!item) return;
    std::string cid = item->data(Qt::UserRole).toString().toStdString();
    auto* canvas = DisplayModel::Instance().GetCanvasById(cid);
    if (!canvas) return;

    bool ok = false;
    QString newName = QInputDialog::getText(this, "Rename Canvas", "Canvas Name:",
                                           QLineEdit::Normal, QString::fromStdString(canvas->name), &ok);
    if (ok && !newName.trimmed().isEmpty()) {
        DisplayModel::Instance().RenameCanvas(cid, newName.trimmed().toStdString());
    }
}

void CanvasListWidget::OnDuplicateCanvas() {
    auto* item = listWidget_->currentItem();
    if (!item) return;
    std::string cid = item->data(Qt::UserRole).toString().toStdString();
    DisplayModel::Instance().DuplicateCanvas(cid);
}

void CanvasListWidget::OnCopyCanvas() {
    auto* item = listWidget_->currentItem();
    if (!item) return;
    std::string cid = item->data(Qt::UserRole).toString().toStdString();
    DisplayModel::Instance().CopyCanvas(cid);
}

void CanvasListWidget::OnPasteCanvas() {
    if (DisplayModel::Instance().HasCopiedCanvas()) {
        DisplayModel::Instance().PasteCanvas();
    }
}

void CanvasListWidget::OnContextMenu(const QPoint& pos) {
    auto* item = listWidget_->itemAt(pos);
    if (item) {
        listWidget_->setCurrentItem(item);
    }

    QMenu menu(this);

    menu.addAction("Add...", this, &CanvasListWidget::OnAddCanvas);
    menu.addSeparator();

    bool hasItem = (item != nullptr);
    QAction* actRename = menu.addAction("Rename (F2)", this, &CanvasListWidget::OnRenameCanvas);
    actRename->setEnabled(hasItem);

    QAction* actDup = menu.addAction("Duplicate (Ctrl+D)", this, &CanvasListWidget::OnDuplicateCanvas);
    actDup->setEnabled(hasItem);

    QAction* actCopy = menu.addAction("Copy (Ctrl+C)", this, &CanvasListWidget::OnCopyCanvas);
    actCopy->setEnabled(hasItem);

    QAction* actPaste = menu.addAction("Paste (Ctrl+V)", this, &CanvasListWidget::OnPasteCanvas);
    actPaste->setEnabled(DisplayModel::Instance().HasCopiedCanvas());

    menu.addSeparator();

    int row = item ? listWidget_->row(item) : -1;
    auto* orderMenu = menu.addMenu("Order");
    QAction* actUp = orderMenu->addAction("Move Up", this, &CanvasListWidget::OnMoveUp);
    QAction* actDown = orderMenu->addAction("Move Down", this, &CanvasListWidget::OnMoveDown);
    actUp->setEnabled(hasItem && row > 0);
    actDown->setEnabled(hasItem && row >= 0 && row + 1 < listWidget_->count());

    menu.addSeparator();
    bool canDelete = hasItem && (DisplayModel::Instance().GetConfig().canvases.size() > 1);
    QAction* actDel = menu.addAction("Remove (Del)", this, &CanvasListWidget::OnDeleteCanvas);
    actDel->setEnabled(canDelete);

    menu.exec(listWidget_->viewport()->mapToGlobal(pos));
}

void CanvasListWidget::OnAddCanvas() {
    const auto& config = DisplayModel::Instance().GetConfig();
    auto nameExists = [&config](const std::string& candidate) {
        for (const auto& c : config.canvases) {
            if (c.name == candidate) return true;
        }
        return false;
    };

    std::string defaultName = "New Canvas";
    if (nameExists(defaultName)) {
        int idx = 2;
        while (nameExists("New Canvas " + std::to_string(idx))) {
            ++idx;
        }
        defaultName = "New Canvas " + std::to_string(idx);
    }

    bool ok = false;
    QString name = QInputDialog::getText(this, "New Virtual Canvas", "Enter canvas name:",
                                       QLineEdit::Normal, QString::fromStdString(defaultName), &ok);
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
