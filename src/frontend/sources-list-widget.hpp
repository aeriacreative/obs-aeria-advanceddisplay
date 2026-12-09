#pragma once

#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QSplitter>
#include <QEvent>
#include "style-constants.hpp"

namespace AeriaDisplay {

class SourcesListWidget : public QWidget {
    Q_OBJECT

public:
    explicit SourcesListWidget(QWidget* parent = nullptr);
    ~SourcesListWidget() override = default;

    void RefreshList();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void OnAddSourceMenu();
    void OnDeleteSource();
    void OnRenameSource();
    void OnDuplicateSource();
    void OnCopySource();
    void OnPasteSource();
    void OnToggleVisibility();
    void OnToggleLock();
    void OnMoveUp();
    void OnMoveDown();
    void OnItemSelectionChanged();
    void OnItemDoubleClicked(QListWidgetItem* item);
    void OnFramesContextMenu(const QPoint& pos);
    void OnInputsContextMenu(const QPoint& pos);

private:
    void SetupUI();
    void SetupShortcuts();
    void PopulateAddMenu(QMenu* menu);
    void ShowContextMenuForList(QListWidget* list, const QPoint& pos);

    QLabel* titleLabel_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QListWidget* framesList_ = nullptr;
    QListWidget* inputsList_ = nullptr;

    MiniIconButton* btnAdd_ = nullptr;
    MiniIconButton* btnDelete_ = nullptr;
    MiniIconButton* btnUp_ = nullptr;
    MiniIconButton* btnDown_ = nullptr;
    bool updating_ = false;
    bool dragInProgress_ = false;
    bool pendingRefresh_ = false;
};

} // namespace AeriaDisplay
