#pragma once

#include <QWidget>
#include <QListWidget>
#include <QLabel>
#include <QFrame>
#include "style-constants.hpp"

namespace AeriaDisplay {

class SourcesListWidget : public QWidget {
    Q_OBJECT

public:
    explicit SourcesListWidget(QWidget* parent = nullptr);
    ~SourcesListWidget() override = default;

    void RefreshList();

private slots:
    void OnAddSourceMenu();
    void OnDeleteSource();
    void OnMoveUp();
    void OnMoveDown();
    void OnItemSelectionChanged();
    void OnItemDoubleClicked(QListWidgetItem* item);

private:
    void SetupUI();
    void PopulateAddMenu(QMenu* menu);

    QLabel* titleLabel_ = nullptr;
    QListWidget* framesList_ = nullptr;
    QFrame* dividerLine_ = nullptr;
    QListWidget* inputsList_ = nullptr;

    MiniIconButton* btnAdd_ = nullptr;
    MiniIconButton* btnDelete_ = nullptr;
    MiniIconButton* btnUp_ = nullptr;
    MiniIconButton* btnDown_ = nullptr;
    bool updating_ = false;
};

} // namespace AeriaDisplay
