#include "sources-list-widget.hpp"
#include "core/display-model.hpp"
#include <obs-module.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QMenu>
#include <QMouseEvent>
#include <QCursor>
#include <QShortcut>
#include <QKeySequence>
#include <QDropEvent>
#include <QDrag>
#include <QMimeData>
#include <QTimer>
#include <functional>
#include <obs-frontend-api.h>
#include <algorithm>
#include <cstring>

namespace AeriaDisplay {

namespace {

// QListWidget yang melaporkan source id + baris tujuan saat item di-drag/drop.
//
// Drag dijalankan manual, bukan lewat QAbstractItemView::startDrag(), karena
// implementasi bawaan memanggil clearOrRemove() setelah drop MoveAction
// (baris ikut terhapus dari view) dan bergantung pada state internal view
// (pressedIndex/currentRow). Dengan memulai drag sendiri dari mouseMoveEvent
// dan menyimpan source id saat drag dimulai, drag kedua dan seterusnya tetap
// berjalan walau daftar sudah dibangun ulang setelah reorder.
class ReorderableListWidget : public QListWidget {
public:
    std::function<void(const QString& sourceId, int toRow)> onReorder;
    std::function<void(bool active)> onDragActiveChanged;

    explicit ReorderableListWidget(QWidget* parent = nullptr) : QListWidget(parent) {}

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton) {
            suppressMoves_ = false;
            pressPos_ = event->position().toPoint();
            QModelIndex idx = indexAt(pressPos_);
            pressRow_ = idx.isValid() ? idx.row() : -1;
        }
        QListWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if ((event->buttons() & Qt::LeftButton) && pressRow_ >= 0) {
            if (!dragActive_ &&
                (event->position().toPoint() - pressPos_).manhattanLength() >=
                    QApplication::startDragDistance()) {
                dragActive_ = true;
                int row = pressRow_;
                pressRow_ = -1;
                suppressMoves_ = true;
                beginDrag(row);
                dragActive_ = false;
            }
            // Jangan teruskan ke base: QAbstractItemView::mouseMoveEvent bisa
            // memulai drag internalnya sendiri dan mengubah state view.
            return;
        }
        // Setelah drag kita selesai, jangan biarkan base memulai drag tandingan
        // sebelum tombol mouse dilepas.
        if ((event->buttons() & Qt::LeftButton) && suppressMoves_) return;
        QListWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        pressRow_ = -1;
        suppressMoves_ = false;
        QListWidget::mouseReleaseEvent(event);
    }

    void startDrag(Qt::DropActions) override {
        // Pengaman: kalau base tetap memanggil startDrag(), tetap jangan pakai
        // implementasi QAbstractItemView::startDrag().
        if (dragActive_) return;
        dragActive_ = true;
        int row = pressRow_ >= 0 ? pressRow_ : currentRow();
        pressRow_ = -1;
        suppressMoves_ = true;
        beginDrag(row);
        dragActive_ = false;
    }

    void dropEvent(QDropEvent* event) override {
        if (!onReorder || event->source() != this) {
            event->ignore();
            return;
        }
        // Hitung posisi sisip dari item di bawah kursor (bukan dari currentRow).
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

        QString sourceId = dragSourceId_;
        dragSourceId_.clear();
        if (sourceId.isEmpty()) return;
        // Urutkan model pada putaran event berikutnya supaya daftar tidak
        // dibangun ulang di tengah proses drop (drag masih berjalan).
        auto reorder = onReorder;
        QTimer::singleShot(0, this, [reorder, sourceId, to]() { reorder(sourceId, to); });
    }

private:
    void beginDrag(int row) {
        auto* item = this->item(row);
        if (!item) return;
        QString sourceId = item->data(Qt::UserRole).toString();
        if (sourceId.isEmpty()) return;
        if (!item->isSelected()) {
            setCurrentItem(item, QItemSelectionModel::ClearAndSelect);
        }
        QModelIndexList indexes = selectionModel()->selectedIndexes();
        if (indexes.isEmpty()) return;
        QMimeData* data = model()->mimeData(indexes);
        if (!data) return;

        dragSourceId_ = sourceId;

        auto* drag = new QDrag(this);
        drag->setMimeData(data);
        // Ghost drag mengikuti tampilan baris yang di-drag (seperti daftar OBS).
        QRect rect = visualRect(model()->index(row, 0));
        if (rect.isValid()) {
            QPixmap pixmap = viewport()->grab(rect);
            if (!pixmap.isNull()) {
                drag->setPixmap(pixmap);
                drag->setHotSpot(QPoint(pixmap.width() / 2, pixmap.height() / 2));
            }
        }

        if (onDragActiveChanged) onDragActiveChanged(true);
        drag->exec(Qt::MoveAction, Qt::MoveAction);
        if (onDragActiveChanged) onDragActiveChanged(false);

        // Bersihkan sisa state view supaya drag berikutnya selalu bisa dimulai.
        stopAutoScroll();
        setState(NoState);
        viewport()->update();
        delete drag;
    }

    QPoint pressPos_;
    int pressRow_ = -1;
    bool dragActive_ = false;
    bool suppressMoves_ = false;
    QString dragSourceId_;
};

void SyncModelFromLists(QListWidget* activeList, QListWidget* otherList,
                        QListWidget* framesList, QListWidget* inputsList, bool& updating) {
    if (updating) return;
    bool ctrlHeld = (QApplication::keyboardModifiers() & Qt::ControlModifier) != 0;
    if (!ctrlHeld && activeList && !activeList->selectedItems().isEmpty() && otherList) {
        updating = true;
        otherList->clearSelection();
        otherList->setCurrentItem(nullptr, QItemSelectionModel::NoUpdate);
        updating = false;
    }
    std::vector<std::string> ids;
    auto collectFrom = [&ids](QListWidget* list) {
        for (int i = 0; i < list->count(); ++i) {
            auto* it = list->item(i);
            if (it && it->isSelected()) {
                ids.push_back(it->data(Qt::UserRole).toString().toStdString());
            }
        }
    };
    collectFrom(framesList);
    collectFrom(inputsList);
    if (ids.empty()) {
        DisplayModel::Instance().ClearSelection();
        return;
    }
    std::string primaryId = ids.front();
    if (activeList) {
        if (auto* cur = activeList->currentItem(); cur && cur->isSelected()) {
            primaryId = cur->data(Qt::UserRole).toString().toStdString();
        }
    }
    DisplayModel::Instance().SetSelectedSources(ids, primaryId);
}

void SyncListsFromModel(QListWidget* framesList, QListWidget* inputsList) {
    if (!framesList || !inputsList) return;
    const auto& selIds = DisplayModel::Instance().GetSelectedSourceIds();
    const std::string& primaryId = DisplayModel::Instance().GetSelectedSourceId();
    auto syncOne = [&](QListWidget* list) {
        list->clearSelection();
        QListWidgetItem* primaryItem = nullptr;
        for (int i = 0; i < list->count(); ++i) {
            auto* it = list->item(i);
            std::string sid = it->data(Qt::UserRole).toString().toStdString();
            bool isSel = std::find(selIds.begin(), selIds.end(), sid) != selIds.end();
            if (isSel) {
                it->setSelected(true);
                if (sid == primaryId || !primaryItem) {
                    primaryItem = it;
                }
            }
        }
        list->setCurrentItem(primaryItem, QItemSelectionModel::NoUpdate);
    };
    syncOne(framesList);
    syncOne(inputsList);
}

QString SourceTypeBadgeText(SourceType type) {
    switch (type) {
    case SourceType::Frame:      return "FRM";
    case SourceType::ProgramOut: return "PGM";
    case SourceType::Scene:      return "SCN";
    case SourceType::Canvas:     return "CVS";
    case SourceType::ObsSource:  return "SRC";
    case SourceType::TestCard:  return "TCR";
    case SourceType::OutputMask: return "MSK";
    }
    return "SRC";
}

QWidget* CreateSourceRowWidget(QListWidget* parentList,
                               const std::string& canvasId,
                               const CanvasSource& src,
                               bool isFrame,
                               const QString& displayText)
{
    auto* row = new QWidget(parentList);
    row->setObjectName("aeriaSourceRow");
    row->setAttribute(Qt::WA_TranslucentBackground);
    row->setStyleSheet("#aeriaSourceRow { background: transparent; }");

    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(6, 2, 2, 2);
    layout->setSpacing(6);
    layout->setAlignment(Qt::AlignVCenter);

    // Inline badge: "<b>FRM</b> - Frame 1" as rich text in one label
    QString badgeAbbr = SourceTypeBadgeText(src.type);
    QString richText = QString("<b>%1</b> - %2").arg(badgeAbbr.toHtmlEscaped(), displayText.toHtmlEscaped());
    auto* nameLabel = new QLabel(row);
    nameLabel->setObjectName("aeriaSourceName");
    nameLabel->setTextFormat(Qt::RichText);
    nameLabel->setText(richText);
    nameLabel->setMinimumWidth(20);
    nameLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    nameLabel->setAttribute(Qt::WA_TranslucentBackground);
    nameLabel->setToolTip(displayText);
    nameLabel->setStyleSheet("#aeriaSourceName { background: transparent; }");
    nameLabel->setEnabled(src.visible);
    layout->addWidget(nameLabel, 1);

    auto* vis = new QCheckBox(row);
    vis->setProperty("class", "checkbox-icon indicator-visibility");
    vis->setChecked(src.visible);
    vis->setFocusPolicy(Qt::NoFocus);
    vis->setCursor(Qt::PointingHandCursor);
    vis->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    vis->setToolTip(src.visible ? "Hide" : "Show");
#ifdef __APPLE__
    vis->setAttribute(Qt::WA_LayoutUsesWidgetRect);
#endif
    RepolishWidget(vis);
    QObject::connect(vis, &QCheckBox::toggled, row, [canvasId, sid = src.id](bool checked) {
        DisplayModel::Instance().SetSourceVisible(canvasId, sid, checked);
    });
    layout->addWidget(vis);

    auto* lock = new QCheckBox(row);
    lock->setProperty("class", "checkbox-icon indicator-lock");
    lock->setChecked(src.locked);
    lock->setFocusPolicy(Qt::NoFocus);
    lock->setCursor(Qt::PointingHandCursor);
    lock->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    lock->setToolTip(src.locked ? "Unlock" : "Lock");
#ifdef __APPLE__
    lock->setAttribute(Qt::WA_LayoutUsesWidgetRect);
#endif
    RepolishWidget(lock);
    QObject::connect(lock, &QCheckBox::toggled, row, [canvasId, sid = src.id](bool checked) {
        DisplayModel::Instance().SetSourceLocked(canvasId, sid, checked);
    });
    layout->addWidget(lock);

    return row;
}

} // namespace

SourcesListWidget::SourcesListWidget(QWidget* parent) : QWidget(parent) {
    SetupUI();
    SetupShortcuts();
    RefreshList();

    connect(&DisplayModel::Instance(), &DisplayModel::SourceListChanged, this, &SourcesListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, &SourcesListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::ConfigChanged, this, &SourcesListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, [this](const std::string&) {
        if (updating_) return;
        updating_ = true;
        SyncListsFromModel(framesList_, inputsList_);
        updating_ = false;
    });
}

void SourcesListWidget::SetupUI() {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 6, 6, 6);
    mainLayout->setSpacing(4);

    // Title Header
    titleLabel_ = CreateSectionTitleLabel(obs_module_text("CanvasSources"), this);
    mainLayout->addWidget(titleLabel_);

    // Upper Zone: FRAMES (inherits active OBS theme)
    auto* framesReorder = new ReorderableListWidget(this);
    framesList_ = framesReorder;
    framesList_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    framesList_->setDragDropMode(QAbstractItemView::InternalMove);
    framesList_->setDefaultDropAction(Qt::MoveAction);
    framesList_->setDropIndicatorShown(true);
    framesList_->setDragEnabled(true);
    framesList_->setAcceptDrops(true);
    framesList_->viewport()->installEventFilter(this);
    framesList_->setContextMenuPolicy(Qt::CustomContextMenu);
    // Frame + mask (upper zone) selesai drag -> urutkan ulang di model.
    auto onDragActiveChanged = [this](bool active) {
        dragInProgress_ = active;
        if (!active && pendingRefresh_) {
            pendingRefresh_ = false;
            // Jalankan setelah reorder yang di-defer supaya urutan terbaru.
            QTimer::singleShot(0, this, [this]() { RefreshList(); });
        }
    };
    framesReorder->onDragActiveChanged = onDragActiveChanged;
    framesReorder->onReorder = [this](const QString& sourceId, int to) {
        auto* canvas = DisplayModel::Instance().GetActiveCanvas();
        if (!canvas || sourceId.isEmpty()) return;
        DisplayModel::Instance().MoveSourceToIndex(canvas->id, sourceId.toStdString(), to);
    };
    connect(framesList_, &QListWidget::itemSelectionChanged, this, [this]() {
        SyncModelFromLists(framesList_, inputsList_, framesList_, inputsList_, updating_);
    });
    connect(framesList_, &QListWidget::itemDoubleClicked, this, &SourcesListWidget::OnItemDoubleClicked);
    connect(framesList_, &QListWidget::customContextMenuRequested, this, &SourcesListWidget::OnFramesContextMenu);

    // Lower Zone: INPUT SOURCES (inherits active OBS theme)
    auto* inputsReorder = new ReorderableListWidget(this);
    inputsList_ = inputsReorder;
    inputsList_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    inputsList_->setDragDropMode(QAbstractItemView::InternalMove);
    inputsList_->setDefaultDropAction(Qt::MoveAction);
    inputsList_->setDropIndicatorShown(true);
    inputsList_->setDragEnabled(true);
    inputsList_->setAcceptDrops(true);
    inputsList_->viewport()->installEventFilter(this);
    inputsList_->setContextMenuPolicy(Qt::CustomContextMenu);
    inputsReorder->onDragActiveChanged = onDragActiveChanged;
    inputsReorder->onReorder = [this](const QString& sourceId, int to) {
        auto* canvas = DisplayModel::Instance().GetActiveCanvas();
        if (!canvas || sourceId.isEmpty()) return;
        // Lower zone starts after all upper-zone rows in the model.
        int target = framesList_->count() + to;
        DisplayModel::Instance().MoveSourceToIndex(canvas->id, sourceId.toStdString(), target);
    };
    connect(inputsList_, &QListWidget::itemSelectionChanged, this, [this]() {
        SyncModelFromLists(inputsList_, framesList_, framesList_, inputsList_, updating_);
    });
    connect(inputsList_, &QListWidget::itemDoubleClicked, this, &SourcesListWidget::OnItemDoubleClicked);
    connect(inputsList_, &QListWidget::customContextMenuRequested, this, &SourcesListWidget::OnInputsContextMenu);

    // Draggable Splitter for Upper Zone (Frames) and Lower Zone (Input Sources)
    splitter_ = new QSplitter(Qt::Vertical, this);
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(4);
    splitter_->addWidget(framesList_);
    splitter_->addWidget(inputsList_);
    splitter_->setSizes({160, 120});

    mainLayout->addWidget(splitter_, 1);

    // Bottom Action Bar (+, trash, up, down)
    auto* bottomBar = new QWidget(this);
    bottomBar->setFixedHeight(28);
    auto* bottomLayout = new QHBoxLayout(bottomBar);
    bottomLayout->setContentsMargins(0, 1, 0, 1);
    bottomLayout->setSpacing(4);

    btnAdd_ = new MiniIconButton(MiniIconButton::IconType::Add, bottomBar);
    btnAdd_->setToolTip("Add Canvas Source / Frame");
    connect(btnAdd_, &QAbstractButton::clicked, this, &SourcesListWidget::OnAddSourceMenu);
    bottomLayout->addWidget(btnAdd_);

    btnDelete_ = new MiniIconButton(MiniIconButton::IconType::Delete, bottomBar);
    btnDelete_->setToolTip("Delete Selected Source/Frame");
    connect(btnDelete_, &QAbstractButton::clicked, this, &SourcesListWidget::OnDeleteSource);
    bottomLayout->addWidget(btnDelete_);

    btnUp_ = new MiniIconButton(MiniIconButton::IconType::Up, bottomBar);
    btnUp_->setToolTip("Move Source/Frame Up");
    connect(btnUp_, &QAbstractButton::clicked, this, &SourcesListWidget::OnMoveUp);
    bottomLayout->addWidget(btnUp_);

    btnDown_ = new MiniIconButton(MiniIconButton::IconType::Down, bottomBar);
    btnDown_->setToolTip("Move Source/Frame Down");
    connect(btnDown_, &QAbstractButton::clicked, this, &SourcesListWidget::OnMoveDown);
    bottomLayout->addWidget(btnDown_);

    bottomLayout->addStretch(1);
    mainLayout->addWidget(bottomBar);
}

void SourcesListWidget::RefreshList() {
    if (dragInProgress_) {
        // Jangan bangun ulang daftar saat drag masih berjalan: item yang
        // sedang di-drag akan terhapus dan drop berikutnya gagal. Tandai
        // saja, lalu rebuild setelah drag selesai.
        pendingRefresh_ = true;
        return;
    }
    updating_ = true;
    framesList_->clear();
    inputsList_->clear();

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) {
        updating_ = false;
        return;
    }

    // Populate Upper Zone: Frames + Output Masking (MSK)
    for (auto& s : canvas->sources) {
        if (!IsOutputTransformType(s.type)) continue;
        auto* item = new QListWidgetItem(framesList_);
        item->setData(Qt::UserRole, QString::fromStdString(s.id));
        item->setSizeHint(QSize(0, 28));
        framesList_->setItemWidget(
            item, CreateSourceRowWidget(framesList_, canvas->id, s, true, QString::fromStdString(s.name)));
    }

    // Populate Lower Zone: input sources (Output Masking tidak ikut di sini).
    for (auto& in : canvas->sources) {
        if (IsOutputTransformType(in.type)) continue;
        QString label = QString::fromStdString(in.name);
        if (in.type != SourceType::Canvas && !in.target_name.empty() && in.target_name != in.name) {
            label += " (" + QString::fromStdString(in.target_name) + ")";
        }
        auto* item = new QListWidgetItem(inputsList_);
        item->setData(Qt::UserRole, QString::fromStdString(in.id));
        item->setSizeHint(QSize(0, 28));
        inputsList_->setItemWidget(
            item, CreateSourceRowWidget(inputsList_, canvas->id, in, false, label));
    }

    SyncListsFromModel(framesList_, inputsList_);
    updating_ = false;
}

bool SourcesListWidget::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        QListWidget* list = nullptr;
        if (watched == framesList_->viewport()) list = framesList_;
        else if (watched == inputsList_->viewport()) list = inputsList_;
        if (list) {
            auto* item = list->itemAt(me->pos());
            if (!item) {
                bool additive = (me->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) != 0;
                if (!additive) {
                    updating_ = true;
                    framesList_->clearSelection();
                    framesList_->setCurrentItem(nullptr, QItemSelectionModel::NoUpdate);
                    inputsList_->clearSelection();
                    inputsList_->setCurrentItem(nullptr, QItemSelectionModel::NoUpdate);
                    updating_ = false;
                    DisplayModel::Instance().ClearSelection();
                    if (me->button() == Qt::LeftButton) {
                        return true;
                    }
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void SourcesListWidget::PopulateAddMenu(QMenu* menu) {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    // 1. Frame
    menu->addAction("Frame (Output Slice)", [this, cid = canvas->id]() {
        DisplayModel::Instance().AddSource(cid, SourceType::Frame);
    });

    // 1a. Output Masking — hanya memotong Canvas Output.
    auto* maskSub = menu->addMenu("Output Masking");
    maskSub->addAction("Rectangle", [this, cid = canvas->id]() {
        std::string id = DisplayModel::Instance().AddSource(cid, SourceType::OutputMask, "Mask Rect");
        auto* c = DisplayModel::Instance().GetCanvasById(cid);
        auto* s = c ? DisplayModel::Instance().GetSourceById(cid, id) : nullptr;
        if (s) {
            OutputMaskSettings om = s->output_mask;
            om.shape = MaskShape::Rectangle;
            DisplayModel::Instance().UpdateOutputMaskSettings(cid, id, om);
        }
    });
    maskSub->addAction("Circle", [this, cid = canvas->id]() {
        std::string id = DisplayModel::Instance().AddSource(cid, SourceType::OutputMask, "Mask Circle");
        auto* c = DisplayModel::Instance().GetCanvasById(cid);
        auto* s = c ? DisplayModel::Instance().GetSourceById(cid, id) : nullptr;
        if (s) {
            OutputMaskSettings om = s->output_mask;
            om.shape = MaskShape::Circle;
            DisplayModel::Instance().UpdateOutputMaskSettings(cid, id, om);
        }
    });

    menu->addSeparator();

    // 1b. TestCard (hanya satu per canvas)
    bool hasTestCard = false;
    for (const auto& s : canvas->sources) {
        if (IsTestCardType(s.type)) { hasTestCard = true; break; }
    }
    QAction* tcAction = menu->addAction("TestCard", [this, cid = canvas->id]() {
        DisplayModel::Instance().AddSource(cid, SourceType::TestCard, "TestCard");
    });
    tcAction->setEnabled(!hasTestCard);
    tcAction->setToolTip(hasTestCard ? "Only one TestCard per Virtual Canvas" : "Add Test Pattern");

    // 2. Program Out
    menu->addAction("Program Out", [this, cid = canvas->id]() {
        DisplayModel::Instance().AddSource(cid, SourceType::ProgramOut, "Program Out");
    });

    // 3. Scene
    auto* sceneSub = menu->addMenu("Scene");
    char** sceneNames = obs_frontend_get_scene_names();
    if (sceneNames) {
        for (char** name = sceneNames; *name != nullptr; ++name) {
            std::string scName = *name;
            sceneSub->addAction(QString::fromStdString(scName), [this, cid = canvas->id, scName]() {
                DisplayModel::Instance().AddSource(cid, SourceType::Scene, scName, scName);
            });
        }
        bfree(sceneNames);
    }

    // 3b. Virtual Canvas (referensi canvas lain; input feed default)
    auto* canvasSub = menu->addMenu("Virtual Canvas");
    {
        const DisplayConfig cfg = DisplayModel::Instance().GetConfigCopy();
        for (const auto& c : cfg.canvases) {
            if (c.id == canvas->id) continue;
            canvasSub->addAction(QString::fromStdString(c.name),
                                 [this, cid = canvas->id, tid = c.id, tname = c.name]() {
                DisplayModel::Instance().AddSource(cid, SourceType::Canvas, tname, tid);
            });
        }
        canvasSub->setEnabled(!canvasSub->actions().isEmpty());
    }

    // 4. OBS Source (hide internal Aeria Virtual Canvas source to prevent recursive loops)
    auto* srcSub = menu->addMenu("Source");
    obs_enum_sources([](void* param, obs_source_t* source) -> bool {
        auto* subMenu = static_cast<QMenu*>(param);
        if (source && subMenu) {
            const char* sid = obs_source_get_id(source);
            if (sid && std::strcmp(sid, "aeria_advanceddisplay_canvas_source") == 0) {
                return true;
            }
            const char* sname = obs_source_get_name(source);
            if (sname && strlen(sname) > 0) {
                std::string strName = sname;
                subMenu->addAction(QString::fromStdString(strName), [strName]() {
                    auto* c = DisplayModel::Instance().GetActiveCanvas();
                    if (c) {
                        DisplayModel::Instance().AddSource(c->id, SourceType::ObsSource, strName, strName);
                    }
                });
            }
        }
        return true;
    }, srcSub);
}

void SourcesListWidget::OnAddSourceMenu() {
    QMenu menu(window() ? window() : this);
    PopulateAddMenu(&menu);
    menu.exec(QCursor::pos());
}

void SourcesListWidget::OnDeleteSource() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    const auto& selIds = DisplayModel::Instance().GetSelectedSourceIds();
    if (selIds.size() > 1) {
        DisplayModel::Instance().RemoveSelectedSources(canvas->id);
        return;
    }

    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    if (!selId.empty()) {
        DisplayModel::Instance().RemoveSource(canvas->id, selId);
    }
}

void SourcesListWidget::OnMoveUp() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    if (!selId.empty()) {
        DisplayModel::Instance().MoveSource(canvas->id, selId, -1);
    }
}

void SourcesListWidget::OnMoveDown() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    if (!selId.empty()) {
        DisplayModel::Instance().MoveSource(canvas->id, selId, 1);
    }
}

void SourcesListWidget::SetupShortcuts() {
    auto bindOn = [this](QListWidget* list, const QKeySequence& seq, auto slot) {
        auto* sc = new QShortcut(seq, list);
        sc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(sc, &QShortcut::activated, this, slot);
    };
    for (QListWidget* list : {framesList_, inputsList_}) {
        bindOn(list, QKeySequence(Qt::Key_F2), &SourcesListWidget::OnRenameSource);
        bindOn(list, QKeySequence(Qt::Key_Delete), &SourcesListWidget::OnDeleteSource);
        bindOn(list, QKeySequence(QKeySequence::Copy), &SourcesListWidget::OnCopySource);
        bindOn(list, QKeySequence(QKeySequence::Paste), &SourcesListWidget::OnPasteSource);
        bindOn(list, QKeySequence("Ctrl+D"), &SourcesListWidget::OnDuplicateSource);
        auto* scEsc = new QShortcut(QKeySequence(Qt::Key_Escape), list);
        scEsc->setContext(Qt::WidgetWithChildrenShortcut);
        connect(scEsc, &QShortcut::activated, this, []() {
            DisplayModel::Instance().ClearSelection();
        });
    }
}

void SourcesListWidget::OnRenameSource() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;
    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    auto* src = DisplayModel::Instance().GetSourceById(canvas->id, selId);
    if (!src) return;

    bool ok = false;
    QString newName = QInputDialog::getText(this, "Rename Source", "Name:",
                                           QLineEdit::Normal, QString::fromStdString(src->name), &ok);
    if (ok && !newName.trimmed().isEmpty()) {
        DisplayModel::Instance().RenameSource(canvas->id, selId, newName.trimmed().toStdString());
    }
}

void SourcesListWidget::OnDuplicateSource() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;
    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    if (!selId.empty()) {
        DisplayModel::Instance().DuplicateSource(canvas->id, selId);
    }
}

void SourcesListWidget::OnCopySource() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;
    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    if (!selId.empty()) {
        DisplayModel::Instance().CopySource(canvas->id, selId);
    }
}

void SourcesListWidget::OnPasteSource() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;
    if (DisplayModel::Instance().HasCopiedSource()) {
        DisplayModel::Instance().PasteSource(canvas->id);
    }
}

void SourcesListWidget::OnToggleVisibility() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;
    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    auto* src = DisplayModel::Instance().GetSourceById(canvas->id, selId);
    if (!src) return;
    bool nextVis = !src->visible;
    const auto& selIds = DisplayModel::Instance().GetSelectedSourceIds();
    if (selIds.size() > 1) {
        for (const auto& id : selIds) {
            DisplayModel::Instance().SetSourceVisible(canvas->id, id, nextVis);
        }
    } else {
        DisplayModel::Instance().SetSourceVisible(canvas->id, selId, nextVis);
    }
}

void SourcesListWidget::OnToggleLock() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;
    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    auto* src = DisplayModel::Instance().GetSourceById(canvas->id, selId);
    if (!src) return;
    bool nextLock = !src->locked;
    const auto& selIds = DisplayModel::Instance().GetSelectedSourceIds();
    if (selIds.size() > 1) {
        for (const auto& id : selIds) {
            DisplayModel::Instance().SetSourceLocked(canvas->id, id, nextLock);
        }
    } else {
        DisplayModel::Instance().SetSourceLocked(canvas->id, selId, nextLock);
    }
}

void SourcesListWidget::OnFramesContextMenu(const QPoint& pos) {
    ShowContextMenuForList(framesList_, pos);
}

void SourcesListWidget::OnInputsContextMenu(const QPoint& pos) {
    ShowContextMenuForList(inputsList_, pos);
}

void SourcesListWidget::ShowContextMenuForList(QListWidget* list, const QPoint& pos) {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas || !list) return;

    auto* item = list->itemAt(pos);
    if (item) {
        std::string sid = item->data(Qt::UserRole).toString().toStdString();
        if (!DisplayModel::Instance().IsSourceSelected(sid)) {
            updating_ = true;
            QListWidget* other = (list == framesList_) ? inputsList_ : framesList_;
            other->clearSelection();
            other->setCurrentItem(nullptr, QItemSelectionModel::NoUpdate);
            list->clearSelection();
            item->setSelected(true);
            list->setCurrentItem(item, QItemSelectionModel::NoUpdate);
            updating_ = false;
            DisplayModel::Instance().SelectSource(sid);
        } else {
            DisplayModel::Instance().SetSelectedSources(DisplayModel::Instance().GetSelectedSourceIds(), sid);
        }
    }

    QMenu menu(window() ? window() : this);

    auto* addSub = menu.addMenu("Add");
    PopulateAddMenu(addSub);

    std::string selId = item ? item->data(Qt::UserRole).toString().toStdString() : std::string();
    auto* src = (!selId.empty()) ? DisplayModel::Instance().GetSourceById(canvas->id, selId) : nullptr;
    std::vector<std::string> targetIds = DisplayModel::Instance().GetSelectedSourceIds();
    if (targetIds.empty() && !selId.empty()) {
        targetIds.push_back(selId);
    }

    menu.addSeparator();

    QAction* actRename = menu.addAction("Rename (F2)", this, &SourcesListWidget::OnRenameSource);
    actRename->setEnabled(src != nullptr);

    QAction* actDup = menu.addAction("Duplicate (Ctrl+D)", this, &SourcesListWidget::OnDuplicateSource);
    actDup->setEnabled(src != nullptr);

    QAction* actCopy = menu.addAction("Copy (Ctrl+C)", this, &SourcesListWidget::OnCopySource);
    actCopy->setEnabled(src != nullptr);

    QAction* actPaste = menu.addAction("Paste (Ctrl+V)", this, &SourcesListWidget::OnPasteSource);
    actPaste->setEnabled(DisplayModel::Instance().HasCopiedSource());

    if (src) {
        menu.addSeparator();

        auto* transformMenu = menu.addMenu("Transform");
        bool editable = !src->locked;

        bool hasFrame = false;
        bool hasUnlockedFrame = false;
        for (const auto& tId : targetIds) {
            auto* ts = DisplayModel::Instance().GetSourceById(canvas->id, tId);
            if (ts && ts->type == SourceType::Frame) {
                hasFrame = true;
                if (!ts->locked) hasUnlockedFrame = true;
            }
        }
        if (hasFrame) {
            QAction* actMatch = transformMenu->addAction("Match Input", [cid = canvas->id, targetIds]() {
                for (const auto& tId : targetIds) {
                    auto* s = DisplayModel::Instance().GetSourceById(cid, tId);
                    if (s && s->type == SourceType::Frame && !s->locked) {
                        DisplayModel::Instance().MatchFrameOutputToInput(cid, tId);
                    }
                }
            });
            actMatch->setEnabled(hasUnlockedFrame);
            transformMenu->addSeparator();
        }

        QAction* actReset = transformMenu->addAction("Reset Transform", [cid = canvas->id, sid = src->id]() {
            DisplayModel::Instance().ResetSourceTransform(cid, sid);
        });
        actReset->setEnabled(editable);

        QAction* actFit = transformMenu->addAction("Fit to Screen", [cid = canvas->id, sid = src->id]() {
            DisplayModel::Instance().FitSourceToCanvas(cid, sid, false);
        });
        actFit->setEnabled(editable);

        QAction* actStretch = transformMenu->addAction("Stretch to Screen", [cid = canvas->id, sid = src->id]() {
            DisplayModel::Instance().FitSourceToCanvas(cid, sid, true);
        });
        actStretch->setEnabled(editable);

        QAction* actCenter = transformMenu->addAction("Center to Screen", [cid = canvas->id, sid = src->id]() {
            DisplayModel::Instance().CenterSourceInCanvas(cid, sid);
        });
        actCenter->setEnabled(editable);

        transformMenu->addSeparator();

        QAction* actFlipH = transformMenu->addAction("Flip Horizontal", [cid = canvas->id, sid = src->id]() {
            auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
            if (!s || s->locked) return;
            DisplayModel::Instance().PushUndoState("Flip Horizontal");
            InputTransform t = s->input;
            t.flip_h = !t.flip_h;
            DisplayModel::Instance().UpdateSourceInput(cid, sid, t);
        });
        actFlipH->setCheckable(true);
        actFlipH->setChecked(src->input.flip_h);
        actFlipH->setEnabled(editable);

        QAction* actFlipV = transformMenu->addAction("Flip Vertical", [cid = canvas->id, sid = src->id]() {
            auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
            if (!s || s->locked) return;
            DisplayModel::Instance().PushUndoState("Flip Vertical");
            InputTransform t = s->input;
            t.flip_v = !t.flip_v;
            DisplayModel::Instance().UpdateSourceInput(cid, sid, t);
        });
        actFlipV->setCheckable(true);
        actFlipV->setChecked(src->input.flip_v);
        actFlipV->setEnabled(editable);

        int row = list->row(item);
        auto* orderMenu = menu.addMenu("Order");
        QAction* actUp = orderMenu->addAction("Move Up", this, &SourcesListWidget::OnMoveUp);
        QAction* actDown = orderMenu->addAction("Move Down", this, &SourcesListWidget::OnMoveDown);
        actUp->setEnabled(row > 0);
        actDown->setEnabled(row >= 0 && row + 1 < list->count());

        menu.addSeparator();
        menu.addAction(src->visible ? "Hide" : "Show", this, &SourcesListWidget::OnToggleVisibility);
        menu.addAction(src->locked ? "Unlock" : "Lock", this, &SourcesListWidget::OnToggleLock);

        menu.addSeparator();
        menu.addAction("Remove (Del)", this, &SourcesListWidget::OnDeleteSource);
    }

    menu.exec(list->viewport()->mapToGlobal(pos));
}

void SourcesListWidget::OnItemDoubleClicked(QListWidgetItem* item) {
    if (!item) return;
    std::string sid = item->data(Qt::UserRole).toString().toStdString();
    DisplayModel::Instance().SelectSource(sid);
    OnRenameSource();
}

void SourcesListWidget::OnItemSelectionChanged() {
    // Handled in individual list lambda
}

} // namespace AeriaDisplay
