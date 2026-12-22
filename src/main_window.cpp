#include "main_window.h"
#include "core/sysdiagrams_decoder.h"
#include "core/schema_patcher.h"

#include <QMenuBar>
#include <QStatusBar>
#include <QFileDialog>
#include <QMessageBox>
#include <QUndoView>
#include <QApplication>
#include <QSettings>

namespace cdclient_manager {

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("CDClient Manager");
    resize(1400, 860);

    undo_stack_ = new QUndoStack(this);

    tabs_          = new QTabWidget;
    table_panel_   = new TableViewPanel(db_, undo_stack_, this);
    patch_panel_   = new PatchLogPanel(db_, this);
    diagram_panel_ = new SchemaDiagramPanel(db_, this);
    loot_panel_    = new LootManagerPanel(db_, undo_stack_, this);
    skill_panel_   = new SkillEditorPanel(this);

    tabs_->addTab(table_panel_,   "Browse && Edit");
    tabs_->addTab(patch_panel_,   "Schema Patches");
    tabs_->addTab(diagram_panel_, "ER Diagram");
    tabs_->addTab(loot_panel_,    "Loot && Vendors");
    tabs_->addTab(skill_panel_,   "Skill Editor");
    setCentralWidget(tabs_);

    connect(table_panel_,   &TableViewPanel::status_message,   this, &MainWindow::on_status_message);
    connect(patch_panel_,   &PatchLogPanel::status_message,    this, &MainWindow::on_status_message);
    connect(diagram_panel_, &SchemaDiagramPanel::status_message, this, &MainWindow::on_status_message);
    connect(loot_panel_,    &LootManagerPanel::status_message, this, &MainWindow::on_status_message);
    connect(skill_panel_,   &SkillEditorPanel::status_message, this, &MainWindow::on_status_message);
    connect(patch_panel_,   &PatchLogPanel::patches_applied,   this, &MainWindow::on_patches_applied);
    connect(diagram_panel_, &SchemaDiagramPanel::table_activated, this, &MainWindow::on_diagram_table_activated);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int idx) {
        if (tabs_->widget(idx) == diagram_panel_)
            diagram_panel_->fit_view();
    });

    setup_menus();
    setup_undo_dock();
    statusBar()->showMessage("No database open");
}

void MainWindow::setup_menus() {
    auto* file_menu = menuBar()->addMenu("&File");
    file_menu->addAction("&Open…", QKeySequence::Open, this, &MainWindow::on_open_file);
    file_menu->addSeparator();
    file_menu->addAction("&Quit", QKeySequence::Quit, qApp, &QApplication::quit);

    auto* edit_menu = menuBar()->addMenu("&Edit");
    auto* undo_act = undo_stack_->createUndoAction(this, "&Undo");
    undo_act->setShortcut(QKeySequence::Undo);
    auto* redo_act = undo_stack_->createRedoAction(this, "&Redo");
    redo_act->setShortcut(QKeySequence::Redo);
    edit_menu->addAction(undo_act);
    edit_menu->addAction(redo_act);

    auto* view_menu = menuBar()->addMenu("&View");
    view_menu->addAction("Undo &History", this, [this] {
        undo_dock_->setVisible(!undo_dock_->isVisible());
    });
    view_menu->addSeparator();
    view_menu->addAction("&ER Diagram",      this, [this]{ tabs_->setCurrentWidget(diagram_panel_); }, QKeySequence("Ctrl+D"));
    view_menu->addAction("Loot && &Vendors", this, [this]{ tabs_->setCurrentWidget(loot_panel_); },   QKeySequence("Ctrl+L"));
    view_menu->addAction("&Skill Editor",    this, [this]{ tabs_->setCurrentWidget(skill_panel_); },  QKeySequence("Ctrl+K"));
}

void MainWindow::setup_undo_dock() {
    undo_view_ = new QUndoView(undo_stack_);
    undo_dock_ = new QDockWidget("Undo History", this);
    undo_dock_->setWidget(undo_view_);
    undo_dock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    addDockWidget(Qt::RightDockWidgetArea, undo_dock_);
    undo_dock_->hide();
}

void MainWindow::open_database(const std::string& path) {
    try {
        db_.open(path);
    } catch (const DbError& e) {
        QMessageBox::critical(this, "Open Failed", QString::fromStdString(e.what()));
        return;
    }

    undo_stack_->clear();
    table_panel_->refresh_table_list();
    patch_panel_->refresh();
    auto_register_fk_patches();
    diagram_panel_->reload();
    loot_panel_->reload();
    skill_panel_->load_database(path);

    refresh_title();
    QSettings settings;
    settings.setValue("last_cdclient", QString::fromStdString(path));
    statusBar()->showMessage(QString("Opened: %1").arg(QString::fromStdString(path)));
}

void MainWindow::auto_register_fk_patches() {
    DiagramData data = decode_sysdiagrams(db_);
    if (!data.error.empty()) return;

    SchemaPatcher patcher(db_);
    patcher.init();
    int registered = 0;
    for (const auto& fk : data.fks) {
        std::string sql = fk_patch_sql(fk, db_);
        if (sql.empty()) continue;
        patcher.register_patch(fk.fk_name,
            "Auto-registered from sysdiagrams: " + fk.parent + " -> " + fk.child
                + " on column '" + fk.column + "'", sql);
        ++registered;
    }
    if (registered > 0) {
        patch_panel_->refresh();
        statusBar()->showMessage(
            QString("Auto-registered %1 FK patches from sysdiagrams").arg(registered), 6000);
    }
}

void MainWindow::on_open_file() {
    QString path = QFileDialog::getOpenFileName(
        this, "Open CDClient SQLite",
        QSettings().value("last_cdclient").toString(),
        "SQLite databases (*.sqlite *.db);;All files (*)");
    if (!path.isEmpty()) open_database(path.toStdString());
}

void MainWindow::on_status_message(const QString& msg) {
    statusBar()->showMessage(msg, 5000);
}

void MainWindow::on_patches_applied() {
    table_panel_->refresh_table_list();
    diagram_panel_->reload();
}

void MainWindow::on_diagram_table_activated(const QString& table_name) {
    tabs_->setCurrentWidget(table_panel_);
    table_panel_->load_table(table_name.toStdString());
}

void MainWindow::refresh_title() {
    if (db_.is_open()) {
        auto p = QString::fromStdString(db_.path());
        setWindowTitle("CDClient Manager — " + p.section('/', -1));
    } else {
        setWindowTitle("CDClient Manager");
    }
}

} // namespace cdclient_manager
