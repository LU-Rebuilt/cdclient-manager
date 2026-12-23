#include "review_panel.h"

#include <QApplication>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QSaveFile>
#include <QVBoxLayout>
#include <array>

namespace cdclient_manager {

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
    auto* check = new QPushButton("Find broken references");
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
    for (auto* b : {changes_, other, save_, check}) top->addWidget(b);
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
}

void ReviewPanel::compare_with(const std::string& path) {
    if (!db_.is_open() || path.empty()) return;
    Busy busy;
    tree_->clear();
    diffs_.clear();
    save_->setEnabled(false);
    try {
        diffs_ = compare(db_, path);
    } catch (const DbError& e) {
        title_->setText(QString::fromUtf8(e.what()));
        return;
    }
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
        : QString("%1 tables differ: %2 rows edited, %3 added, %4 removed. Compared with %5")
              .arg(diffs_.size()).arg(edited).arg(added).arg(removed).arg(QString::fromStdString(path)));
    save_->setEnabled(!diffs_.empty());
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
    tree_->setHeaderLabels({"Where", "Value", "Row"});
    int total = 0;
    auto report = [&](const QString& title, const std::string& table, const std::string& sql) {
        std::vector<std::array<QVariant, 3>> rows;  // rowid, value, first column
        try {
            db_.query(sql, [&](sqlite3_stmt* s) { rows.push_back({db_.value(s, 0), db_.value(s, 1), db_.value(s, 2)}); });
        } catch (const DbError&) { return; }  // a version without that table or column
        if (rows.empty()) return;
        total += static_cast<int>(rows.size());
        auto* top = new QTreeWidgetItem(tree_, {QString("%1: %2 rows").arg(title).arg(rows.size())});
        for (const auto& [rowid, value, first] : rows) {
            auto* item = new QTreeWidgetItem(top, {QString::fromStdString(table), shown(value), shown(first)});
            item->setData(0, Qt::UserRole, QString::fromStdString(table));
            item->setData(0, Qt::UserRole + 1, rowid);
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
    title_->setText(QString("%1 references lead nowhere. The original game data has many of these too; double-click one to go to it.").arg(total));
}

} // namespace cdclient_manager
