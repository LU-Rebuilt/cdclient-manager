#pragma once
// animations_view.h — "Animations": what an object does when, from the Animations rows of its
// animation groups, each played on its model beside the list.

#include "core/editor.h"
#include "core/relations.h"
#include "preview_view.h"

#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

namespace resource_manager {

// RenderComponent.animationGroupIDs, "2024,2025", of one object.
std::vector<qlonglong> animation_groups(DbManager& db, qlonglong object);

class AnimationsView : public QWidget {
    Q_OBJECT
public:
    AnimationsView(Editor& editor, Names& names, QWidget* parent = nullptr);
    void show_object(qlonglong object);
    QTreeWidget* tree() const { return tree_; }
    PreviewView* preview() const { return preview_; }
    // A copy of the row, to be changed.
    bool add_like(QTreeWidgetItem* row);

private:
    void edited(QTreeWidgetItem* item, int column);
    void chosen();

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    qlonglong object_ = -1;
    bool filling_ = false;
    QLabel* about_;
    QTreeWidget* tree_;
    QPushButton *add_, *remove_;
    PreviewView* preview_;
};

} // namespace resource_manager
