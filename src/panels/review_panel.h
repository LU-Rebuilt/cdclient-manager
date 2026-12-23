#pragma once
// review_panel.h — what was changed since the backup (or any other database), and references
// that lead nowhere.

#include "core/compare.h"
#include "core/editor.h"
#include "core/relations.h"

#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

namespace cdclient_manager {

class ReviewPanel : public QWidget {
    Q_OBJECT
public:
    ReviewPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    void set_backup(const std::string& path);  // what changes are compared with
    void compare_with(const std::string& path);
    void check_references();
    // Show what an SQL file would change; apply() then makes the changes, as one step to undo.
    bool preview(const QString& sql_path);
    bool apply();
    QTreeWidget* tree() const { return tree_; }

signals:
    void status_message(const QString& msg);
    void go_to_row(const std::string& table, int64_t rowid);

private:
    void save_sql();
    void show_diffs(const QString& what);

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    std::string backup_;
    std::vector<TableDiff> diffs_;
    QLabel* title_;
    QPushButton *changes_, *save_, *apply_;
    QTreeWidget* tree_;
};

} // namespace cdclient_manager
