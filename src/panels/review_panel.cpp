#include "review_panel.h"
#include "core/client_files.h"
#include "core/client_mods.h"
#include "core/server_migration.h"

#include <algorithm>
#include <map>
#include <optional>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QSettings>
#include <QVBoxLayout>
#include <QRegularExpression>
#include <array>

namespace resource_manager {

static QString shown(const QVariant& v) { return v.isValid() ? DbManager::display(v) : "NULL"; }

struct Busy {
    Busy() { QApplication::setOverrideCursor(Qt::WaitCursor); }
    ~Busy() { QApplication::restoreOverrideCursor(); }
};

ReviewPanel::ReviewPanel(Editor& editor, Names& names, QWidget* parent)
    : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
    title_ = new QLabel;
    title_->setWordWrap(true);
    changes_ = new QPushButton("Show my changes");
    changes_->setToolTip("Compared with the backup made when the database was first opened here");
    auto* other = new QPushButton("Compare with…");
    save_ = new QPushButton("Save changes as SQL…");
    package_ = new QPushButton("Save as package…");
    package_->setToolTip("The changes and the edited game text in one file, for the Merge tab of others");
    connect(package_, &QPushButton::clicked, this, &ReviewPanel::ask_package);
    server_ = new QPushButton("Save for server…");
    server_->setToolTip("A migration for DarkflameServer. It goes in the server's migrations/cdserver folder; the master server runs it once, at its next start");
    connect(server_, &QPushButton::clicked, this, &ReviewPanel::ask_migration);
    auto* import = new QPushButton("Import SQL…");
    import->setToolTip("Shows what the file would change first");
    apply_ = new QPushButton("Apply these changes");
    apply_->hide();
    auto* check = new QPushButton("Find broken references");
    connect(import, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, "Import SQL", {}, "SQL (*.sql);;All files (*)");
        if (!path.isEmpty()) preview(path);
    });
    connect(apply_, &QPushButton::clicked, this, &ReviewPanel::apply);
    connect(changes_, &QPushButton::clicked, this, [this] { compare_with(backup_); });
    connect(other, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, "Compare with", {}, "SQLite databases (*.sqlite *.db);;All files (*)");
        if (!path.isEmpty()) compare_with(path.toStdString());
    });
    connect(save_, &QPushButton::clicked, this, &ReviewPanel::save_sql);
    connect(check, &QPushButton::clicked, this, &ReviewPanel::check_references);

    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Where", "Before", "After"});
    tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tree_->setAlternatingRowColors(true);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const QVariant rowid = item->data(0, Qt::UserRole + 1);
        if (rowid.isValid()) emit go_to_row(item->data(0, Qt::UserRole).toString().toStdString(), rowid.toLongLong());
    });

    auto* top = new QHBoxLayout;
    for (auto* b : {changes_, other, save_, package_, server_, import, check, apply_}) top->addWidget(b);
    top->addStretch();
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(title_);
    layout->addWidget(tree_);
    set_backup("");
}

void ReviewPanel::set_backup(const std::string& path) {
    backup_ = path;
    diffs_.clear();
    tree_->clear();
    title_->clear();
    changes_->setEnabled(!path.empty());
    save_->setEnabled(false);
    package_->setEnabled(false);
    server_->setEnabled(false);
    apply_->hide();
}

void ReviewPanel::compare_with(const std::string& path) {
    if (!db_.is_open() || path.empty()) return;
    Busy busy;
    tree_->clear();
    diffs_.clear();
    save_->setEnabled(false);
    package_->setEnabled(false);
    server_->setEnabled(false);
    apply_->hide();
    try {
        diffs_ = compare(db_, path);
    } catch (const DbError& e) {
        title_->setText(QString::fromUtf8(e.what()));
        return;
    }
    compared_ = path;
    package_->setEnabled(!diffs_.empty() || !package_text().isEmpty());
    server_->setEnabled(!diffs_.empty());
    show_diffs(QString("Compared with %1").arg(QString::fromStdString(path)));
}

bool ReviewPanel::preview(const QString& sql_path) {
    if (!db_.is_open()) return false;
    Busy busy;
    tree_->clear();
    diffs_.clear();
    save_->setEnabled(false);
    package_->setEnabled(false);
    server_->setEnabled(false);
    apply_->hide();
    QFile file(sql_path);
    try {
        if (!file.open(QIODevice::ReadOnly)) throw DbError("Could not open " + sql_path.toStdString());
        diffs_ = preview_sql(db_, file.readAll());
    } catch (const DbError& e) {
        title_->setText("Nothing was changed. " + QString::fromUtf8(e.what()).left(1000));
        return false;
    }
    show_diffs(QFileInfo(sql_path).fileName() + " would make these changes. Nothing is changed yet");
    apply_->setVisible(!diffs_.empty());
    return true;
}

bool ReviewPanel::apply() {
    apply_->hide();
    const std::vector<TableDiff> diffs = diffs_;
    if (!editor_.run("Import SQL", [&](Batch& b) { resource_manager::apply(b, diffs); })) return false;
    title_->setText("The changes were made. Undo takes them back.");
    return true;
}

void ReviewPanel::show_diffs(const QString& what) {
    tree_->setHeaderLabels({"Where", "Before", "After"});
    size_t edited = 0, added = 0, removed = 0;
    constexpr size_t kShown = 2000;  // rows per table; the SQL has all of them
    for (const TableDiff& d : diffs_) {
        edited += d.edited.size();
        added += d.added.size();
        removed += d.removed.size();
        auto* table = new QTreeWidgetItem(tree_, {QString::fromStdString(d.table)});
        if (!d.note.empty()) {
            table->setText(1, QString::fromStdString(d.note));
            continue;
        }
        table->setText(0, QString("%1: %2 edited, %3 added, %4 removed").arg(QString::fromStdString(d.table))
                              .arg(d.edited.size()).arg(d.added.size()).arg(d.removed.size()));
        size_t rows = 0;
        for (const RowEdit& e : d.edited) {
            if (++rows > kShown) break;
            const QString name = names_.name(d.table, e.key.toLongLong());
            auto* row = new QTreeWidgetItem(table, {QString("%1 %2  %3").arg(QString::fromStdString(d.key), shown(e.key), name)});
            const QVariant rowid = db_.first("SELECT rowid FROM " + DbManager::quoted(d.table) + " WHERE " + DbManager::quoted(d.key) + "=?;", {e.key});
            row->setData(0, Qt::UserRole, QString::fromStdString(d.table));
            row->setData(0, Qt::UserRole + 1, rowid);
            for (const auto& c : e.cells) new QTreeWidgetItem(row, {QString::fromStdString(c.column), shown(c.before), shown(c.after)});
            row->setExpanded(true);
        }
        auto list = [&](const std::vector<RowValues>& all, const QString& what, int column) {
            for (const RowValues& values : all) {
                if (++rows > kShown) return;
                QString name = names_.name(d.table, values.front().second.toLongLong());
                for (const auto& [column, value] : values)
                    if (name.isEmpty()) name = names_.meaning(d.table, column, value);
                auto* row = new QTreeWidgetItem(table, {QString("%1: %2 %3  %4").arg(what, QString::fromStdString(values.front().first), shown(values.front().second), name)});
                for (const auto& [name, value] : values) {
                    if (!value.isValid()) continue;
                    auto* cell = new QTreeWidgetItem(row, {QString::fromStdString(name)});
                    cell->setText(column, shown(value));
                }
            }
        };
        list(d.added, "added", 2);
        list(d.removed, "removed", 1);
        if (rows > kShown) new QTreeWidgetItem(table, {QString("… and more. The SQL file has them all.")});
        table->setExpanded(diffs_.size() < 10);
    }
    title_->setText(diffs_.empty() ? "No differences."
        : QString("%1 tables differ: %2 rows edited, %3 added, %4 removed. %5.")
              .arg(diffs_.size()).arg(edited).arg(added).arg(removed).arg(what));
    save_->setEnabled(!diffs_.empty());
}

// The game text from before: the copy made with its first edit, or that of the other database
QString ReviewPanel::package_text() const {
    const QString now = names_.locale().path();
    if (now.isEmpty() || compared_.empty()) return {};
    const QFileInfo info(now);
    const QString before = compared_ == backup_ ? backup_of_locale(now) : locale_beside(QString::fromStdString(compared_));
    return QFileInfo(before).isFile() && QFileInfo(before) != info ? before : QString();
}

ModPackage ReviewPanel::package() const { return make_package(compared_, db_.path(), package_text(), names_.locale().path()); }

bool ReviewPanel::save_package(const ModPackage& package, const QString& path, const std::vector<std::pair<QString, QString>>& files) {
    try {
        Busy busy;
        write_package_file(path, package, files);
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return false;
    }
    emit status_message("Saved " + path);
    return true;
}

bool ReviewPanel::save_migration(const ModPackage& package, const QString& path) {
    try {
        if (const QString problem = migration_problem(path); !problem.isEmpty()) throw DbError(problem.toStdString());
        const QByteArray sql = write_migration(package);
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(sql) != sql.size() || !file.commit())
            throw DbError("Could not write " + path.toStdString() + ": " + file.errorString().toStdString());
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return false;
    }
    emit status_message("Saved " + path + ". After more changes, save under a new number: the server runs a file only once.");
    return true;
}

void ReviewPanel::ask_migration() {
    const QString folder = QSettings().value("migrations").toString();
    const QString path = QFileDialog::getSaveFileName(this, "Save as a migration for DarkflameServer",
        (folder.isEmpty() ? QString() : folder + "/") + QString("%1_my_changes.sql").arg(next_migration(folder)), "SQL (*.sql)");
    if (path.isEmpty()) return;
    QSettings().setValue("migrations", QFileInfo(path).absolutePath());
    ModPackage made;
    try {
        Busy busy;
        made = package();
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return;
    }
    save_migration(made, path);
}

void ReviewPanel::ask_package() {
    ModPackage made;
    try {
        Busy busy;
        made = package();
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle("Save as package");
    auto* form = new QFormLayout(&dialog);
    auto *name = new QLineEdit, *version = new QLineEdit("1.0"), *author = new QLineEdit(QSettings().value("package_author").toString());
    auto* about = new QPlainTextEdit;
    about->setTabChangesFocus(true);
    about->setFixedHeight(90);
    form->addRow("Name", name);
    form->addRow("Version", version);
    form->addRow("Author", author);
    form->addRow("What it does", about);
    auto* holds = new QLabel(QString("Changed rows: %1. Changed texts: %2. ").arg(made.rows.size()).arg(made.texts.size()));
    form->addRow(holds);
    auto* list = new QListWidget;
    list->setMinimumSize(520, 150);
    const QString res = res_folder(db_.path());
    auto add = [list, res](const QString& place, bool on) {
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->text().compare(place, Qt::CaseInsensitive) == 0) return;
        auto* item = new QListWidgetItem(place, list);
        item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        item->setData(Qt::UserRole, QDir(res).filePath(place.mid(4)));
    };
    if (!res.isEmpty())
        try {
            Busy busy;
            DbManager old;
            old.open(compared_, false);
            const auto [named, used] = files_named(made, old, res);
            for (const QString& f : named) add(f, true);
            for (const QString& f : used) add(f, false);
        } catch (const DbError&) {}  // then they are only added by hand
    auto* more = new QPushButton("Add files…");
    more->setEnabled(!res.isEmpty());
    connect(more, &QPushButton::clicked, &dialog, [&] {
        for (const QString& file : QFileDialog::getOpenFileNames(&dialog, "Files in the client's res folder", res)) {
            const QString place = "res/" + QDir(res).relativeFilePath(file);
            QString why;
            if (allowed_file(place, &why).isEmpty()) emit editor_.failed(why);
            else add(place, true);
        }
    });
    form->addRow("Files", list);
    form->addRow("", more);
    auto* hint = new QLabel(res.isEmpty() ? "To add files, choose the client's res folder in the Preview tab of any object."
                                          : "Ticked: files that only your changes name. Not ticked: textures and animations those use; tick the ones you made. Leave out the game's own files.");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray;");
    form->addRow("", hint);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto* save = buttons->button(QDialogButtonBox::Save);
    save->setEnabled(false);
    connect(name, &QLineEdit::textChanged, save, [save](const QString& text) { save->setEnabled(!text.trimmed().isEmpty()); });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) return;
    made.name = name->text().trimmed();
    made.version = version->text().trimmed();
    made.author = author->text().trimmed();
    made.about = about->toPlainText().trimmed();
    QSettings().setValue("package_author", made.author);
    QString file = made.name;
    file.replace(QRegularExpression("[^\\w.-]+"), "-");
    const QString path = QFileDialog::getSaveFileName(this, "Save as package", file + ".cdpackage", "CDClient packages (*.cdpackage)");
    if (path.isEmpty()) return;
    std::vector<std::pair<QString, QString>> files;
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->checkState() == Qt::Checked) files.emplace_back(list->item(i)->text(), list->item(i)->data(Qt::UserRole).toString());
    save_package(made, path, files);
}

void ReviewPanel::save_sql() {
    const QString path = QFileDialog::getSaveFileName(this, "Save changes as SQL", "changes.sql", "SQL (*.sql)");
    if (path.isEmpty()) return;
    QSaveFile file(path);
    const QByteArray text = QByteArray::fromStdString(diff_sql(diffs_));
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit())
        emit editor_.failed("Could not write " + path + ": " + file.errorString());
    else
        emit status_message("Saved " + path);
}

void ReviewPanel::check_references() {
    if (!db_.is_open()) return;
    Busy busy;
    tree_->clear();
    diffs_.clear();
    save_->setEnabled(false);
    package_->setEnabled(false);
    server_->setEnabled(false);
    apply_->hide();
    tree_->setHeaderLabels({"Where", "Value", "Row"});
    // The game's own data has thousands of these, so what is new since the backup comes first
    std::optional<DbManager> old;
    if (!backup_.empty() && QFileInfo::exists(QString::fromStdString(backup_)))
        try {
            old.emplace();
            old->open(backup_, false);
        } catch (const DbError&) { old.reset(); }
    int total = 0, fresh = 0;
    std::vector<QTreeWidgetItem*> tops;
    using Line = std::array<QVariant, 3>;  // rowid, value, first column
    auto report = [&](const QString& title, const std::string& table, const std::string& sql) {
        std::vector<Line> rows;
        try {
            db_.query(sql, [&](sqlite3_stmt* s) { rows.push_back({db_.value(s, 0), db_.value(s, 1), db_.value(s, 2)}); });
        } catch (const DbError&) { return; }  // a version without that table or column
        if (rows.empty()) return;
        std::map<QString, int> before;
        const auto name = [](const Line& l) { return shown(l[1]) + QChar(0x1f) + shown(l[2]); };
        if (old)
            try {
                old->query(sql, [&](sqlite3_stmt* s) { ++before[name({QVariant(), old->value(s, 1), old->value(s, 2)})]; });
            } catch (const DbError&) {}
        std::vector<bool> is_new;
        for (const Line& l : rows) {
            const auto it = before.find(name(l));
            is_new.push_back(old && (it == before.end() || it->second-- <= 0));
        }
        const int count = static_cast<int>(std::count(is_new.begin(), is_new.end(), true));
        total += static_cast<int>(rows.size());
        fresh += count;
        auto* top = new QTreeWidgetItem({QString("%1: %2 rows").arg(title).arg(rows.size()) + (count ? QString(", %1 new").arg(count) : QString())});
        if (count) tree_->insertTopLevelItem(static_cast<int>(std::count_if(tops.begin(), tops.end(), [](const auto* t) { return t->data(0, Qt::UserRole + 2).toBool(); })), top);
        else tree_->addTopLevelItem(top);
        top->setData(0, Qt::UserRole + 2, count > 0);
        tops.push_back(top);
        QFont bold = tree_->font();
        bold.setBold(true);
        for (const bool wanted : {true, false})
            for (size_t i = 0; i < rows.size(); ++i) {
                if (is_new[i] != wanted) continue;
                auto* item = new QTreeWidgetItem(top, {QString::fromStdString(table) + (wanted ? "  (new)" : ""), shown(rows[i][1]), shown(rows[i][2])});
                item->setData(0, Qt::UserRole, QString::fromStdString(table));
                item->setData(0, Qt::UserRole + 1, rows[i][0]);
                if (wanted) item->setFont(0, bold);
            }
        if (count) {
            top->setFont(0, bold);
            top->setExpanded(true);
        }
    };
    for (const Relation& r : relations()) {
        const std::string column = DbManager::quoted(r.column);
        const auto names = db_.column_names(r.table);
        if (names.empty()) continue;
        // 0 and -1 stand for "none" in many columns.
        report(QString("%1.%2 → %3 that is not there").arg(r.table, r.column, r.parent), r.table,
               "SELECT rowid, " + column + ", " + DbManager::quoted(names.front()) + " FROM " + DbManager::quoted(r.table) + " WHERE " +
               column + " NOT IN (0, -1) AND " + column + " NOT IN (SELECT " + DbManager::quoted(r.parent_column) + " FROM " +
               DbManager::quoted(r.parent) + " WHERE " + DbManager::quoted(r.parent_column) + " IS NOT NULL);");
    }
    for (const ComponentType& c : component_types()) {
        if (!*c.table) continue;
        report(QString("Component %1 (%2) → %3 that is not there").arg(c.type).arg(c.name, c.table), "ComponentsRegistry",
               "SELECT rowid, component_id, id FROM ComponentsRegistry WHERE component_type=" + std::to_string(c.type) +
               " AND component_id > 0 AND component_id NOT IN (SELECT " + DbManager::quoted(c.key) + " FROM " + DbManager::quoted(c.table) +
               " WHERE " + DbManager::quoted(c.key) + " IS NOT NULL);");
    }
    title_->setText((old ? fresh ? QString("%1 references lead nowhere since your changes; they come first. %2 more did before.").arg(fresh).arg(total - fresh)
                                 : QString("Your changes left no reference that leads nowhere. %1 did before them, most of them in the game's own data.").arg(total)
                         : QString("%1 references lead nowhere. The original game data has many of these too.").arg(total)) + " Double-click one to go to it.");
}

} // namespace resource_manager
