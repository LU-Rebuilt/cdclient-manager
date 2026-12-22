#pragma once
// main_window.h — Main application window for CDClient Manager.

#include "core/db_manager.h"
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

namespace cdclient_manager {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

    void open_database(const std::string& path);

private slots:
    void on_open_file();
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

    QTabWidget*          tabs_;
    TableViewPanel*      table_panel_;
    PatchLogPanel*       patch_panel_;
    SchemaDiagramPanel*  diagram_panel_;
    LootManagerPanel*    loot_panel_;
    SkillEditorPanel*    skill_panel_;

    QDockWidget* undo_dock_;
    QUndoView*   undo_view_;
};

} // namespace cdclient_manager
