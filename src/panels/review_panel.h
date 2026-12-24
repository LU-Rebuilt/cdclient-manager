#pragma once
// review_panel.h — what was changed since the backup (or any other database), and references
// that lead nowhere.

#include "core/compare.h"
#include "core/editor.h"
#include "core/package.h"
#include "core/relations.h"

#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

namespace resource_manager {

class ReviewPanel : public QWidget {
    Q_OBJECT
public:
    ReviewPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    void set_backup(const std::string& path);  // what changes are compared with
    void compare_with(const std::string& path);
    void check_references();
    // All checks for what goes to others. Returns how much is wrong.
    int check_all();
    // Show what an SQL file would change; apply() then makes the changes, as one step to undo.
    bool preview(const QString& sql_path);
    bool apply();
    // What was compared last as a package, with the game text changed since its own backup.
    ModPackage package() const;
    // files: see write_package_file().
    bool save_package(const ModPackage& package, const QString& path, const std::vector<std::pair<QString, QString>>& files = {});
    // For DarkflameServer's migrations/cdserver folder.
    bool save_migration(const ModPackage& package, const QString& path);
    QTreeWidget* tree() const { return tree_; }

signals:
    void status_message(const QString& msg);
    void go_to_row(const std::string& table, int64_t rowid);
    void open_record(const std::string& table, qlonglong key);

private:
    void save_sql();
    void ask_package();
    void ask_migration();
    QString package_text() const;
    void show_diffs(const QString& what);

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    std::string backup_, compared_;
    std::vector<TableDiff> diffs_;
    QLabel* title_;
    QPushButton *changes_, *save_, *package_, *server_, *apply_;
    QTreeWidget* tree_;
};

} // namespace resource_manager
