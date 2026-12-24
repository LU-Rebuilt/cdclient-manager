#pragma once
// uses_view.h — "Used by": everything that names the open thing by its number.

#include "core/uses.h"

#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>
#include <functional>

namespace resource_manager {

class UsesView : public QWidget {
    Q_OBJECT
public:
    UsesView(DbManager& db, Names& names, QWidget* parent = nullptr);
    void show_thing(const std::string& table, qlonglong key);
    void look_in_files();
    const QTreeWidget* tree() const { return tree_; }
    // What a double-click does: opens what the row belongs to; a behavior stays here, with its own uses.
    void activate(QTreeWidgetItem* item);
    void back();

signals:
    void open_record(const std::string& table, qlonglong key);
    void go_to_row(const std::string& table, int64_t rowid);

private:
    void fill();
    QTreeWidgetItem* group(const QString& title);

    DbManager& db_;
    Names& names_;
    std::vector<std::pair<std::string, qlonglong>> path_;  // the thing, then the behaviors looked into
    QLabel* about_;
    QTreeWidget* tree_;
    QPushButton *back_, *files_;
};

} // namespace resource_manager
