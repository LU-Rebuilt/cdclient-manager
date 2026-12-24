#include "main_window.h"
#include "core/client_unpack.h"
#include "core/client_files.h"
#include "core/sysdiagrams_decoder.h"
#include "core/schema_patcher.h"
#include "core/fdb_files.h"

#include <QProgressDialog>
#include <QCloseEvent>
#include <QMenuBar>
#include <QStatusBar>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QUndoView>
#include <functional>
#include <QApplication>
#include <QSettings>

namespace resource_manager {

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("LU Resource Manager");
    resize(1400, 860);

    undo_stack_ = new QUndoStack(this);
    editor_ = new Editor(db_, undo_stack_, this);
    editor_->set_locale(&names_.locale());
    connect(editor_, &Editor::failed, this, &MainWindow::show_error);

    tabs_          = new QTabWidget;
    table_panel_   = new TableViewPanel(*editor_, names_, this);
    record_panel_  = new RecordPanel(*editor_, names_, this);
    lists_panel_   = new ListsPanel(*editor_, names_, this);
    levels_panel_  = new LevelsPanel(*editor_, names_, this);
    review_panel_  = new ReviewPanel(*editor_, names_, this);
    merge_panel_   = new MergePanel(*editor_, names_, this);
    mods_panel_    = new ModsPanel(*editor_, this);
    patch_panel_   = new PatchLogPanel(db_, this);
    diagram_panel_ = new SchemaDiagramPanel(db_, this);
    loot_panel_    = new LootManagerPanel(*editor_, names_, this);
    skill_panel_   = new SkillEditorPanel(this);
    scripts_panel_ = new ScriptsPanel(*editor_, names_, this);

    tabs_->addTab(record_panel_,  "Objects && Missions");
    tabs_->addTab(lists_panel_,   "Lists");
    tabs_->addTab(table_panel_,   "Tables");
    tabs_->addTab(loot_panel_,    "Loot && Vendors");
    tabs_->addTab(levels_panel_,  "Levels");
    tabs_->addTab(skill_panel_,   "Skill Editor");
    tabs_->addTab(scripts_panel_, "Scripts");
    tabs_->addTab(review_panel_,  "Changes && Checks");
    tabs_->addTab(merge_panel_,   "Merge");
    tabs_->addTab(mods_panel_,    "Mods");
    tabs_->addTab(patch_panel_,   "Relations");
    tabs_->addTab(diagram_panel_, "ER Diagram");
    setCentralWidget(tabs_);

    connect(table_panel_,   &TableViewPanel::status_message,   this, &MainWindow::on_status_message);
    connect(patch_panel_,   &PatchLogPanel::status_message,    this, &MainWindow::on_status_message);
    connect(diagram_panel_, &SchemaDiagramPanel::status_message, this, &MainWindow::on_status_message);
    connect(loot_panel_,    &LootManagerPanel::status_message, this, &MainWindow::on_status_message);
    connect(skill_panel_,   &SkillEditorPanel::status_message, this, &MainWindow::on_status_message);
    connect(patch_panel_,   &PatchLogPanel::patches_applied,   this, &MainWindow::on_patches_applied);
    connect(diagram_panel_, &SchemaDiagramPanel::table_activated, this, &MainWindow::on_diagram_table_activated);
    connect(record_panel_, &RecordPanel::status_message, this, &MainWindow::on_status_message);
    connect(lists_panel_, &ListsPanel::status_message, this, &MainWindow::on_status_message);
    auto open = [this](const std::string& table, qlonglong key) {
        if (RecordPanel::shows(table)) tabs_->setCurrentWidget(record_panel_);
        record_panel_->open(table, key);
    };
    connect(lists_panel_, &ListsPanel::open_record, this, open);
    connect(levels_panel_, &LevelsPanel::open_record, this, open);
    connect(loot_panel_, &LootManagerPanel::open_record, this, open);
    connect(review_panel_, &ReviewPanel::open_record, this, open);
    connect(scripts_panel_, &ScriptsPanel::open_record, this, open);
    connect(scripts_panel_, &ScriptsPanel::go_to_row, this, &MainWindow::go_to_row);
    connect(scripts_panel_, &ScriptsPanel::status_message, this, &MainWindow::on_status_message);
    connect(record_panel_, &RecordPanel::edit_script, this, [this](const QString& path) {
        if (scripts_panel_->open_script(path)) tabs_->setCurrentWidget(scripts_panel_);
    });
    connect(record_panel_, &RecordPanel::new_script, this, [this](qlonglong object) {
        tabs_->setCurrentWidget(scripts_panel_);
        scripts_panel_->ask_new(object);
    });
    connect(record_panel_, &RecordPanel::try_loot, this, [this](qlonglong object) {
        tabs_->setCurrentWidget(loot_panel_);
        loot_panel_->try_object(object);
    });
    connect(review_panel_, &ReviewPanel::status_message, this, &MainWindow::on_status_message);
    connect(mods_panel_, &ModsPanel::status_message, this, &MainWindow::on_status_message);
    connect(mods_panel_, &ModsPanel::failed, this, &MainWindow::show_error);
    connect(merge_panel_, &MergePanel::status_message, this, &MainWindow::on_status_message);
    connect(merge_panel_, &MergePanel::install_files, mods_panel_, [this](const QString& package) { mods_panel_->install(package, false); });
    connect(record_panel_, &RecordPanel::go_to_row, this, &MainWindow::go_to_row);
    connect(review_panel_, &ReviewPanel::go_to_row, this, &MainWindow::go_to_row);
    connect(editor_, &Editor::changed, this, [this](const std::vector<Change>& changes) {
        for (const Change& c : changes) {
            const bool behavior = c.table.starts_with("Behavior") || c.table == "SkillBehavior" || c.table == "ObjectSkills";
            skills_stale_ |= behavior || c.table == "Objects";
        }
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this, last = static_cast<QWidget*>(nullptr)](int idx) mutable {
        QWidget* now = tabs_->widget(idx);
        if (now == skill_panel_ && skills_stale_) {
            skill_panel_->load_database(db_.path());
            skills_stale_ = false;
        }
        // The skill editor writes to the file itself.
        if (last == skill_panel_ && now != skill_panel_ && table_panel_->model()->current_table().find("Behavior") != std::string::npos)
            table_panel_->reload();
        last = now;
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
    file_menu->addAction("&Export as cdclient.fdb…", QKeySequence("Ctrl+E"), this, &MainWindow::export_fdb);
    file_menu->addAction("Save a &copy for other tools (SQLite)…", this, &MainWindow::export_sqlite);
    file_menu->addAction("&Unpack a client…", this, &MainWindow::unpack);
    file_menu->addAction("Load game &text (locale.xml)…", this, &MainWindow::load_locale);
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

    auto* help_menu = menuBar()->addMenu("&Help");
    help_menu->addAction("&About", this, [this] {
        QMessageBox::about(this, "About LU Resource Manager",
            QString("<h3>LU Resource Manager %1</h3>"
                    "<p>An editor for the database, the text and the files of the LEGO Universe client.</p>"
                    "<p><a href=\"https://github.com/LU-Rebuilt/resource-manager\">github.com/LU-Rebuilt/resource-manager</a><br>"
                    "Copyright (C) 2026 the LU-Rebuilt contributors<br>"
                    "Free software under the GNU Affero General Public License, version 3. The licenses of the libraries in it are in THIRD_PARTY_NOTICES.</p>"
                    "<p>LEGO Universe was developed by NetDevil and published by the LEGO Group. LEGO and LEGO Universe are trademarks of the LEGO Group. "
                    "This project is not affiliated with or endorsed by the LEGO Group, NetDevil or Gazillion Entertainment.</p>").arg(QApplication::applicationVersion()));
    });
}

void MainWindow::setup_undo_dock() {
    undo_view_ = new QUndoView(undo_stack_);
    undo_dock_ = new QDockWidget("Undo History", this);
    undo_dock_->setWidget(undo_view_);
    undo_dock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    addDockWidget(Qt::RightDockWidgetArea, undo_dock_);
    undo_dock_->hide();
}

std::string MainWindow::backup_path(const std::string& path) { return DbManager::backup_path(path); }

void MainWindow::show_error(const QString& message) {
    statusBar()->showMessage(message, 10000);
    QMessageBox::warning(this, "Not done", message);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (scripts_panel_->may_leave()) QMainWindow::closeEvent(event);
    else event->ignore();
}

void MainWindow::open_database(const std::string& chosen) {
    if (!scripts_panel_->may_leave()) return;
    std::string path = chosen;
    if (QString::fromStdString(path).endsWith(".fdb", Qt::CaseInsensitive)) {
        const QFileInfo fdb(QString::fromStdString(path));
        const QString to = QFileDialog::getSaveFileName(this, "The .fdb is converted to SQLite for editing. Save that as",
            QSettings().value("last_folder", QDir::homePath()).toString() + "/" + fdb.completeBaseName() + ".sqlite", "SQLite databases (*.sqlite)");
        if (to.isEmpty()) return;
        try {
            // Never on top of the open file
            if (db_.is_open() && QFileInfo(to) == QFileInfo(QString::fromStdString(db_.path())))
                throw DbError("That file is open. Choose another name.");
            QFile::remove(QString::fromStdString(backup_path(to.toStdString())));  // of the replaced file
            fdb_to_sqlite(path, to.toStdString());
        } catch (const DbError& e) {
            show_error(QString::fromUtf8(e.what()));
            return;
        }
        path = to.toStdString();
    }

    const std::string backup = backup_path(path);
    try {
        if (!QFileInfo::exists(QString::fromStdString(path))) throw DbError("There is no file " + path);
        db_.open(path);
        if (!QFileInfo::exists(QString::fromStdString(backup))) {
            const std::string part = backup + ".part";
            QFile::remove(QString::fromStdString(part));
            db_.copy_to(part);
            if (!QFile::rename(QString::fromStdString(part), QString::fromStdString(backup))) throw DbError("Could not write the backup " + backup);
        }
    } catch (const DbError& e) {
        if (db_.path() == path) db_.close();  // no edits without a backup
        QMessageBox::critical(this, "Open Failed", QString::fromUtf8(e.what()));
        return;
    }

    undo_stack_->clear();
    skills_stale_ = false;
    // The client keeps its text in locale/, beside res/.
    const QString folder = QFileInfo(QString::fromStdString(path)).path();
    for (const QString& locale : {folder + "/locale.xml", folder + "/../locale/locale.xml", QSettings().value("locale").toString()}) {
        if (locale.isEmpty() || !QFileInfo::exists(locale)) continue;
        try {
            names_.locale().load(locale);
            break;
        } catch (const DbError& e) {
            statusBar()->showMessage(QString::fromUtf8(e.what()), 8000);
        }
    }
    table_panel_->refresh_table_list();
    patch_panel_->refresh();
    auto_register_fk_patches();
    record_panel_->reload();
    lists_panel_->reload();
    levels_panel_->reload();
    review_panel_->set_backup(backup);
    merge_panel_->reload();
    mods_panel_->reload();
    diagram_panel_->reload();
    loot_panel_->reload();
    skill_panel_->load_database(path);
    scripts_panel_->reload();

    refresh_title();
    QSettings settings;
    settings.setValue("last_cdclient", QString::fromStdString(path));
    settings.setValue("last_folder", folder);
    statusBar()->showMessage(QString("Opened %1. Edits are saved at once; the original is in %2")
                                 .arg(QString::fromStdString(path), QFileInfo(QString::fromStdString(backup)).fileName()), 15000);
}

static QString exported(const std::function<void()>& write) {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    try {
        write();
    } catch (const DbError& e) {
        error = QString::fromUtf8(e.what());
    }
    QApplication::restoreOverrideCursor();
    return error;
}

void MainWindow::export_fdb() {
    if (!db_.is_open()) return;
    const QString path = QFileDialog::getSaveFileName(this, "Export as .fdb",
        QSettings().value("last_folder", QDir::homePath()).toString() + "/cdclient.fdb", "LEGO Universe database (*.fdb)");
    if (path.isEmpty()) return;
    const QString error = exported([&] { write_fdb(db_, path.toStdString()); });
    if (error.isEmpty()) statusBar()->showMessage("Exported " + path, 10000);
    else show_error(error);
}

void MainWindow::export_sqlite() {
    if (!db_.is_open()) return;
    const QString path = QFileDialog::getSaveFileName(this, "Save a copy for other tools",
        QSettings().value("last_folder", QDir::homePath()).toString() + "/cdclient copy.sqlite", "SQLite databases (*.sqlite)");
    if (path.isEmpty()) return;
    const QString error = exported([&] { write_sqlite(db_, path.toStdString()); });
    if (error.isEmpty()) statusBar()->showMessage("Saved " + path + ". Edits made here from now on are not in it.", 10000);
    else show_error(error);
}

void MainWindow::load_locale() {
    const QString path = QFileDialog::getOpenFileName(this, "Load game text", QSettings().value("locale").toString(), "locale.xml (*.xml)");
    if (path.isEmpty()) return;
    try {
        names_.locale().load(path);
        undo_stack_->clear();  // its text edits were in the other file
        QSettings().setValue("locale", path);
        record_panel_->reload();
        lists_panel_->reload();
        levels_panel_->reload();
    } catch (const DbError& e) {
        show_error(QString::fromUtf8(e.what()));
    }
}

void MainWindow::go_to_row(const std::string& table, int64_t rowid) {
    tabs_->setCurrentWidget(table_panel_);
    table_panel_->show_row(table, rowid);
}

void MainWindow::auto_register_fk_patches() {
    SchemaPatcher patcher(db_);
    patcher.init();
    const int registered = register_fk_patches(db_, patcher);
    if (registered > 0) {
        patch_panel_->refresh();
        statusBar()->showMessage(
            QString("%1 relations from the database diagram can be added").arg(registered), 6000);
    }
}

void MainWindow::unpack() {
    const QString from = QFileDialog::getExistingDirectory(this, "The packed client: the folder with client and versions in it");
    if (from.isEmpty()) return;
    try {
        const PackedClient packed = find_packed_client(from);
        if (QMessageBox::information(this, "Unpack a client",
                                     QString("%1 files, %2 GB. The game reads files of mods only when it is unpacked, so this makes an unpacked copy in a folder you choose next. The packed client stays as it is.\n\n"
                                             "In the copy boot.cfg is changed (USE_CATALOG and MANIFESTFILE), so that the game reads the folders and does not fetch the original files again. Start the copy with legouniverse.exe; "
                                             "the launcher could put the packs back.").arg(packed.files).arg((packed.size >> 20) / 1024.0, 0, 'f', 1),
                                     QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) return;
        const QString in = QFileDialog::getExistingDirectory(this, "Where the copy goes", QFileInfo(packed.root).absolutePath());
        if (in.isEmpty()) return;
        QString to = QDir(in).filePath(QFileInfo(packed.root).fileName() + "-unpacked");
        for (int i = 2; QFileInfo::exists(to); ++i) to = QDir(in).filePath(QString("%1-unpacked-%2").arg(QFileInfo(packed.root).fileName()).arg(i));
        QProgressDialog bar("Unpacking…", "Stop", 0, packed.files, this);
        bar.setWindowModality(Qt::WindowModal);
        bar.setMinimumDuration(0);
        const Unpacking made = unpack_client(packed, to, [&](int done, int of, const QString& now) {
            bar.setMaximum(of);
            bar.setValue(done);
            bar.setLabelText(QFontMetrics(bar.font()).elidedText(now, Qt::ElideMiddle, 420));
            return !bar.wasCanceled();
        });
        bar.close();
        QStringList text{QString("%1 files came out of the packs, %2 were copied. The client is in %3.").arg(made.unpacked).arg(made.copied).arg(made.client)};
        if (!made.missing.isEmpty()) text << QString("%1 files of its list were nowhere: %2").arg(made.missing.size()).arg(made.missing.mid(0, 5).join(", "));
        if (!made.damaged.isEmpty()) text << QString("%1 are not as the list says: %2").arg(made.damaged.size()).arg(made.damaged.mid(0, 5).join(", "));
        remember_res_folder(made.client + "/res");
        const QString fdb = made.client + "/res/cdclient.fdb";
        if (!QFileInfo::exists(fdb)) {
            QMessageBox::information(this, "Unpack a client", text.join("\n"));
        } else if (QMessageBox::question(this, "Unpack a client", text.join("\n") + "\n\nOpen its database now?") == QMessageBox::Yes) {
            open_database(fdb.toStdString());
        }
    } catch (const DbError& e) {
        show_error(QString::fromUtf8(e.what()));
    }
}

void MainWindow::on_open_file() {
    QString path = QFileDialog::getOpenFileName(
        this, "Open a CDClient database",
        QSettings().value("last_cdclient").toString(),
        "CDClient databases (*.sqlite *.db *.fdb);;All files (*)");
    if (!path.isEmpty()) open_database(path.toStdString());
}

void MainWindow::on_status_message(const QString& msg) {
    statusBar()->showMessage(msg, 5000);
}

void MainWindow::on_patches_applied() {
    undo_stack_->clear();  // the tables were made again
    table_panel_->reload();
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
        setWindowTitle("LU Resource Manager — " + p.section('/', -1));
    } else {
        setWindowTitle("LU Resource Manager");
    }
}

} // namespace resource_manager
