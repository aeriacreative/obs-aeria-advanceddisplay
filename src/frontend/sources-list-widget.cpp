#include "sources-list-widget.hpp"
#include "core/display-model.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QCursor>
#include <QShortcut>
#include <QKeySequence>
#include <obs-frontend-api.h>

namespace AeriaDisplay {

namespace {

QString SourceTypeBadgeText(SourceType type) {
    switch (type) {
    case SourceType::Frame:      return "FRM";
    case SourceType::ProgramOut: return "PGM";
    case SourceType::Scene:      return "SCN";
    case SourceType::Canvas:     return "CNV";
    case SourceType::ObsSource:  return "SRC";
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
    row->setAttribute(Qt::WA_TranslucentBackground);
    row->setStyleSheet("QWidget { background: transparent; }");

    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(4, 1, 2, 1);
    layout->setSpacing(6);

    auto* badge = new QLabel(SourceTypeBadgeText(src.type), row);
    badge->setFixedWidth(28);
    badge->setAlignment(Qt::AlignCenter);
    badge->setStyleSheet(QString(
        "background: #303542; color: %1; border-radius: 2px; font-size: 9px; font-weight: bold; padding: 1px 2px;"
    ).arg(src.visible ? "#B8BEC9" : "#6D7482"));
    layout->addWidget(badge);

    auto* nameLabel = new QLabel(displayText, row);
    nameLabel->setMinimumWidth(20);
    nameLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    nameLabel->setToolTip(displayText);
    nameLabel->setStyleSheet(QString(
        "background: transparent; color: %1; font-size: 11px; %2"
    ).arg(src.visible ? "#E6E8EC" : "#737A87", isFrame ? "font-weight: bold;" : ""));
    layout->addWidget(nameLabel, 1);

    auto* btnEye = new MiniIconButton(
        src.visible ? MiniIconButton::IconType::EyeVisible : MiniIconButton::IconType::EyeHidden,
        row, true);
    btnEye->setFocusPolicy(Qt::NoFocus);
    btnEye->setToolTip(src.visible ? "Hide" : "Show");
    QObject::connect(btnEye, &QPushButton::clicked, row, [canvasId, sid = src.id, nextVis = !src.visible]() {
        DisplayModel::Instance().SetSourceVisible(canvasId, sid, nextVis);
    });
    layout->addWidget(btnEye);

    auto* btnLock = new MiniIconButton(
        src.locked ? MiniIconButton::IconType::LockClosed : MiniIconButton::IconType::LockOpen,
        row, true);
    btnLock->setFocusPolicy(Qt::NoFocus);
    btnLock->setToolTip(src.locked ? "Unlock" : "Lock");
    QObject::connect(btnLock, &QPushButton::clicked, row, [canvasId, sid = src.id, nextLock = !src.locked]() {
        DisplayModel::Instance().SetSourceLocked(canvasId, sid, nextLock);
    });
    layout->addWidget(btnLock);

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
    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, [this](const std::string& sid) {
        if (updating_) return;
        updating_ = true;
        if (sid.empty()) {
            framesList_->clearSelection();
            inputsList_->clearSelection();
            updating_ = false;
            return;
        }
        bool found = false;
        for (int i = 0; i < framesList_->count(); ++i) {
            if (framesList_->item(i)->data(Qt::UserRole).toString().toStdString() == sid) {
                framesList_->setCurrentRow(i);
                inputsList_->clearSelection();
                found = true;
                break;
            }
        }
        if (!found) {
            for (int i = 0; i < inputsList_->count(); ++i) {
                if (inputsList_->item(i)->data(Qt::UserRole).toString().toStdString() == sid) {
                    inputsList_->setCurrentRow(i);
                    framesList_->clearSelection();
                    break;
                }
            }
        }
        updating_ = false;
    });
}

void SourcesListWidget::SetupUI() {
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(6, 6, 6, 6);
    mainLayout->setSpacing(4);

    // Title Header
    titleLabel_ = new QLabel("Canvas Sources", this);
    titleLabel_->setStyleSheet(kPanelTitleStylesheet);
    mainLayout->addWidget(titleLabel_);

    const QString kRowListStyle =
        "QListWidget { background: #23262E; color: #E6E8EC; border: 1px solid #3A3F4B; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 11px; padding: 2px; outline: 0; }"
        "QListWidget::item { padding: 0px 2px; border-radius: 2px; margin-bottom: 1px; }"
        "QListWidget::item:hover { background: #2F3440; }"
        "QListWidget::item:selected { background: #2B5CD6; color: #FFFFFF; }";

    const QString kLowerListStyle =
        "QListWidget { background: #1F222A; color: #E6E8EC; border: 1px solid #3A3F4B; border-radius: 3px; font-family: 'Segoe UI', sans-serif; font-size: 11px; padding: 2px; outline: 0; }"
        "QListWidget::item { padding: 0px 2px; border-radius: 2px; margin-bottom: 1px; }"
        "QListWidget::item:hover { background: #2F3440; }"
        "QListWidget::item:selected { background: #2B5CD6; color: #FFFFFF; }";

    // Upper Zone: FRAMES
    framesList_ = new QListWidget(this);
    framesList_->setStyleSheet(kRowListStyle);
    framesList_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(framesList_, &QListWidget::itemSelectionChanged, this, [this]() {
        if (updating_) return;
        auto* item = framesList_->currentItem();
        if (item) {
            updating_ = true;
            inputsList_->clearSelection();
            updating_ = false;
            std::string sid = item->data(Qt::UserRole).toString().toStdString();
            DisplayModel::Instance().SelectSource(sid);
        }
    });
    connect(framesList_, &QListWidget::itemDoubleClicked, this, &SourcesListWidget::OnItemDoubleClicked);
    connect(framesList_, &QListWidget::customContextMenuRequested, this, &SourcesListWidget::OnFramesContextMenu);

    // Lower Zone: INPUT SOURCES
    inputsList_ = new QListWidget(this);
    inputsList_->setStyleSheet(kLowerListStyle);
    inputsList_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(inputsList_, &QListWidget::itemSelectionChanged, this, [this]() {
        if (updating_) return;
        auto* item = inputsList_->currentItem();
        if (item) {
            updating_ = true;
            framesList_->clearSelection();
            updating_ = false;
            std::string sid = item->data(Qt::UserRole).toString().toStdString();
            DisplayModel::Instance().SelectSource(sid);
        }
    });
    connect(inputsList_, &QListWidget::itemDoubleClicked, this, &SourcesListWidget::OnItemDoubleClicked);
    connect(inputsList_, &QListWidget::customContextMenuRequested, this, &SourcesListWidget::OnInputsContextMenu);

    // Draggable Splitter for Upper Zone (Frames) and Lower Zone (Input Sources)
    splitter_ = new QSplitter(Qt::Vertical, this);
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(5);
    splitter_->setStyleSheet(kSplitterStylesheet);
    splitter_->addWidget(framesList_);
    splitter_->addWidget(inputsList_);
    splitter_->setSizes({160, 120});

    mainLayout->addWidget(splitter_, 1);

    // Bottom Action Bar (+, trash, up, down)
    auto* bottomBar = new QWidget(this);
    auto* bottomLayout = new QHBoxLayout(bottomBar);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(4);

    btnAdd_ = new MiniIconButton(MiniIconButton::IconType::Add, this);
    btnAdd_->setToolTip("Add Canvas Source / Frame");
    connect(btnAdd_, &QPushButton::clicked, this, &SourcesListWidget::OnAddSourceMenu);
    bottomLayout->addWidget(btnAdd_);

    btnDelete_ = new MiniIconButton(MiniIconButton::IconType::Delete, this);
    btnDelete_->setToolTip("Delete Selected Source/Frame");
    connect(btnDelete_, &QPushButton::clicked, this, &SourcesListWidget::OnDeleteSource);
    bottomLayout->addWidget(btnDelete_);

    btnUp_ = new MiniIconButton(MiniIconButton::IconType::Up, this);
    btnUp_->setToolTip("Move Source/Frame Up");
    connect(btnUp_, &QPushButton::clicked, this, &SourcesListWidget::OnMoveUp);
    bottomLayout->addWidget(btnUp_);

    btnDown_ = new MiniIconButton(MiniIconButton::IconType::Down, this);
    btnDown_->setToolTip("Move Source/Frame Down");
    connect(btnDown_, &QPushButton::clicked, this, &SourcesListWidget::OnMoveDown);
    bottomLayout->addWidget(btnDown_);

    bottomLayout->addStretch(1);
    mainLayout->addWidget(bottomBar);
}

void SourcesListWidget::RefreshList() {
    updating_ = true;
    framesList_->clear();
    inputsList_->clear();

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) {
        updating_ = false;
        return;
    }

    const std::string& selId = DisplayModel::Instance().GetSelectedSourceId();
    int frameSel = -1;
    int inputSel = -1;

    // Populate Frames (Upper Zone)
    auto frames = canvas->GetFrames();
    for (size_t i = 0; i < frames.size(); ++i) {
        auto* f = frames[i];
        auto* item = new QListWidgetItem(framesList_);
        item->setData(Qt::UserRole, QString::fromStdString(f->id));
        item->setSizeHint(QSize(0, 26));
        framesList_->setItemWidget(
            item, CreateSourceRowWidget(framesList_, canvas->id, *f, true, QString::fromStdString(f->name)));
        if (f->id == selId) {
            frameSel = static_cast<int>(i);
        }
    }

    // Populate Inputs (Lower Zone)
    auto inputs = canvas->GetInputSources();
    for (size_t i = 0; i < inputs.size(); ++i) {
        auto* in = inputs[i];
        QString label = QString::fromStdString(in->name);
        if (!in->target_name.empty() && in->target_name != in->name) {
            label += " (" + QString::fromStdString(in->target_name) + ")";
        }
        auto* item = new QListWidgetItem(inputsList_);
        item->setData(Qt::UserRole, QString::fromStdString(in->id));
        item->setSizeHint(QSize(0, 26));
        inputsList_->setItemWidget(
            item, CreateSourceRowWidget(inputsList_, canvas->id, *in, false, label));
        if (in->id == selId) {
            inputSel = static_cast<int>(i);
        }
    }

    if (frameSel >= 0) {
        framesList_->setCurrentRow(frameSel);
    } else if (inputSel >= 0) {
        inputsList_->setCurrentRow(inputSel);
    }
    updating_ = false;
}

void SourcesListWidget::PopulateAddMenu(QMenu* menu) {
    menu->setStyleSheet(kMenuStylesheet);

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    // 1. FRAME
    menu->addAction("FRAME (Output Slice)", [this, cid = canvas->id]() {
        DisplayModel::Instance().AddSource(cid, SourceType::Frame);
    });

    menu->addSeparator();

    // 2. PROGRAM OUT
    menu->addAction("PROGRAM OUT", [this, cid = canvas->id]() {
        DisplayModel::Instance().AddSource(cid, SourceType::ProgramOut, "PROGRAM OUT");
    });

    // 3. SCENE
    auto* sceneSub = menu->addMenu("SCENE");
    sceneSub->setStyleSheet(kMenuStylesheet);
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

    // 4. CANVAS
    auto* canvasSub = menu->addMenu("CANVAS");
    canvasSub->setStyleSheet(kMenuStylesheet);
    const auto& config = DisplayModel::Instance().GetConfig();
    for (const auto& c : config.canvases) {
        if (c.id != canvas->id) {
            canvasSub->addAction(QString::fromStdString(c.name), [this, cid = canvas->id, targetId = c.id, targetName = c.name]() {
                DisplayModel::Instance().AddSource(cid, SourceType::Canvas, targetName, targetId);
            });
        }
    }

    // 5. OBS SOURCE
    auto* srcSub = menu->addMenu("SOURCE");
    srcSub->setStyleSheet(kMenuStylesheet);
    obs_enum_sources([](void* param, obs_source_t* source) -> bool {
        auto* subMenu = static_cast<QMenu*>(param);
        if (source && subMenu) {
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
    QMenu menu(this);
    PopulateAddMenu(&menu);
    menu.exec(QCursor::pos());
}

void SourcesListWidget::OnDeleteSource() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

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
    if (src) {
        DisplayModel::Instance().SetSourceVisible(canvas->id, selId, !src->visible);
    }
}

void SourcesListWidget::OnToggleLock() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;
    std::string selId = DisplayModel::Instance().GetSelectedSourceId();
    auto* src = DisplayModel::Instance().GetSourceById(canvas->id, selId);
    if (src) {
        DisplayModel::Instance().SetSourceLocked(canvas->id, selId, !src->locked);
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
        list->setCurrentItem(item);
        std::string sid = item->data(Qt::UserRole).toString().toStdString();
        DisplayModel::Instance().SelectSource(sid);
    }

    QMenu menu(this);
    menu.setStyleSheet(kMenuStylesheet);

    auto* addSub = menu.addMenu("Add");
    PopulateAddMenu(addSub);

    std::string selId = item ? item->data(Qt::UserRole).toString().toStdString() : std::string();
    auto* src = (!selId.empty()) ? DisplayModel::Instance().GetSourceById(canvas->id, selId) : nullptr;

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
        transformMenu->setStyleSheet(kMenuStylesheet);
        bool editable = !src->locked;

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
        orderMenu->setStyleSheet(kMenuStylesheet);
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
