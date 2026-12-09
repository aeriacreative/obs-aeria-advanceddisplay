#pragma once

#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include "style-constants.hpp"

namespace AeriaDisplay {

class CanvasListWidget : public QWidget {
    Q_OBJECT

public:
    explicit CanvasListWidget(QWidget* parent = nullptr);
    ~CanvasListWidget() override = default;

    void RefreshList();

private slots:
    void OnAddCanvas();
    void OnDeleteCanvas();
    void OnRenameCanvas();
    void OnDuplicateCanvas();
    void OnCopyCanvas();
    void OnPasteCanvas();
    void OnMoveUp();
    void OnMoveDown();
    void OnItemSelectionChanged();
    void OnItemDoubleClicked(QListWidgetItem* item);
    void OnContextMenu(const QPoint& pos);

private:
    void SetupUI();
    void SetupShortcuts();

    QLabel* titleLabel_ = nullptr;
    QListWidget* listWidget_ = nullptr;
    MiniIconButton* btnAdd_ = nullptr;
    MiniIconButton* btnDelete_ = nullptr;
    MiniIconButton* btnUp_ = nullptr;
    MiniIconButton* btnDown_ = nullptr;
    bool updating_ = false;
    bool dragInProgress_ = false;
    bool pendingRefresh_ = false;
};

} // namespace AeriaDisplay
