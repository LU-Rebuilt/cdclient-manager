#pragma once
// main_window.h — Main application window for LU Resource Manager.

#include "core/editor.h"
#include "core/relations.h"
#include "panels/record_panel.h"
#include "panels/merge_panel.h"
#include "panels/mods_panel.h"
#include "panels/review_panel.h"
#include "panels/scripts_panel.h"
#include "panels/levels_panel.h"
#include "panels/lists_panel.h"
#include "panels/table_view_panel.h"
#include "panels/patch_log_panel.h"
#include "panels/schema_diagram_panel.h"
#include "loot/loot_manager_panel.h"
#include "skill_editor/skill_editor_panel.h"

#include <QMainWindow>
#include <QTabWidget>
#include <QUndoStack>
#include <QDockWidget>
#include <string>

class QUndoView;

namespace resource_manager {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

    // A .sqlite is edited in place, after a backup beside it. A .fdb is first converted to a
    // .sqlite the user names.
    void open_database(const std::string& path);
    static std::string backup_path(const std::string& path);

protected:
    void closeEvent(QCloseEvent* event) override;

private slots:
    void on_open_file();
    void export_fdb();
    void export_sqlite();
    void load_locale();
    void unpack();
    void go_to_row(const std::string& table, int64_t rowid);
    void show_error(const QString& message);
    void on_status_message(const QString& msg);
    void on_patches_applied();
    void on_diagram_table_activated(const QString& table_name);

private:
    void setup_menus();
    void setup_undo_dock();
    void refresh_title();
    void auto_register_fk_patches();

    DbManager    db_;
    QUndoStack*  undo_stack_;
    Editor*      editor_;
    Names        names_{db_};
    bool         skills_stale_ = false;  // the skill editor keeps its own copy of the data

    QTabWidget*          tabs_;
    TableViewPanel*      table_panel_;
    RecordPanel*         record_panel_;
    ListsPanel*          lists_panel_;
    LevelsPanel*         levels_panel_;
    ReviewPanel*         review_panel_;
    MergePanel*          merge_panel_;
    ModsPanel*           mods_panel_;
    PatchLogPanel*       patch_panel_;
    SchemaDiagramPanel*  diagram_panel_;
    LootManagerPanel*    loot_panel_;
    SkillEditorPanel*    skill_panel_;
    ScriptsPanel*        scripts_panel_;

    QDockWidget* undo_dock_;
    QUndoView*   undo_view_;
};

} // namespace resource_manager
