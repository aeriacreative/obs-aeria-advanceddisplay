#include "sources-list-widget.hpp"
#include "core/display-model.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QCursor>
#include <obs-frontend-api.h>

namespace AeriaDisplay {

SourcesListWidget::SourcesListWidget(QWidget* parent) : QWidget(parent) {
    SetupUI();
    RefreshList();

    connect(&DisplayModel::Instance(), &DisplayModel::SourceListChanged, this, &SourcesListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, &SourcesListWidget::RefreshList);
    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, [this](const std::string& sid) {
        if (updating_) return;
        updating_ = true;
        // Check frames list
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
    titleLabel_->setStyleSheet("font-family: 'Segoe UI', sans-serif; font-size: 11px; font-weight: bold; color: #FFF; background: #181B24; padding: 4px 6px; border: 1px solid #363E52; border-radius: 2px;");
    mainLayout->addWidget(titleLabel_);

    // Upper Zone: FRAMES
    framesList_ = new QListWidget(this);
    framesList_->setStyleSheet(
        "QListWidget { background: #1C202A; color: #E0E0E0; border: 1px solid #363E52; border-radius: 2px; font-family: 'Segoe UI', sans-serif; font-size: 11px; padding: 2px; }"
        "QListWidget::item { padding: 4px 8px; border-radius: 2px; margin-bottom: 2px; font-weight: bold; }"
        "QListWidget::item:hover { background: #282E3C; }"
        "QListWidget::item:selected { background: #00D2FF; color: #000; }"
    );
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

    // Lower Zone: INPUT SOURCES
    inputsList_ = new QListWidget(this);
    inputsList_->setStyleSheet(
        "QListWidget { background: #181B24; color: #C0C0C0; border: 1px solid #363E52; border-radius: 2px; font-family: 'Segoe UI', sans-serif; font-size: 11px; padding: 2px; }"
        "QListWidget::item { padding: 4px 8px; border-radius: 2px; margin-bottom: 2px; }"
        "QListWidget::item:hover { background: #282E3C; }"
        "QListWidget::item:selected { background: #00D2FF; color: #000; font-weight: bold; }"
    );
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

    // Draggable Splitter for Upper Zone (Frames) and Lower Zone (Input Sources)
    splitter_ = new QSplitter(Qt::Vertical, this);
    splitter_->setChildrenCollapsible(false);
    splitter_->setHandleWidth(5);
    splitter_->setStyleSheet(
        "QSplitter::handle:vertical {"
        "    background-color: #363E52;"
        "    height: 3px;"
        "    margin: 2px 0;"
        "    border-radius: 1px;"
        "}"
        "QSplitter::handle:vertical:hover {"
        "    background-color: #00D2FF;"
        "}"
    );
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
        auto* item = new QListWidgetItem(QString::fromStdString(f->name), framesList_);
        item->setData(Qt::UserRole, QString::fromStdString(f->id));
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
        auto* item = new QListWidgetItem(label, inputsList_);
        item->setData(Qt::UserRole, QString::fromStdString(in->id));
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

void SourcesListWidget::OnItemDoubleClicked(QListWidgetItem* item) {
    if (!item) return;
    std::string sid = item->data(Qt::UserRole).toString().toStdString();
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    auto* src = DisplayModel::Instance().GetSourceById(canvas->id, sid);
    if (!src) return;

    bool ok = false;
    QString newName = QInputDialog::getText(this, "Rename Source", "Name:",
                                           QLineEdit::Normal, QString::fromStdString(src->name), &ok);
    if (ok && !newName.trimmed().isEmpty()) {
        src->name = newName.trimmed().toStdString();
        item->setText(newName.trimmed());
        emit DisplayModel::Instance().SourceListChanged();
    }
}

void SourcesListWidget::OnItemSelectionChanged() {
    // Handled in individual list lambda
}

} // namespace AeriaDisplay
