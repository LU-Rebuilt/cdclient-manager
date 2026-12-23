#include "editor.h"

#include <QUndoCommand>
#include <algorithm>

namespace cdclient_manager {

static QVariant id(int64_t rowid) { return QVariant(static_cast<qlonglong>(rowid)); }

static void write(DbManager& db, const Change& c) {
    const std::string table = DbManager::quoted(c.table);
    std::string sql;
    std::vector<QVariant> values;
    if (c.kind == Change::Kind::Delete) {
        sql = "DELETE FROM " + table;
    } else if (c.kind == Change::Kind::Insert) {
        std::string names = "rowid", marks = "?";
        values.push_back(id(c.rowid));
        for (const auto& [name, value] : c.after) {
            names += ", " + DbManager::quoted(name);
            marks += ", ?";
            values.push_back(value);
        }
        db.run("INSERT INTO " + table + " (" + names + ") VALUES (" + marks + ");", values);
        return;
    } else {
        for (const auto& [name, value] : c.after) {
            sql += (sql.empty() ? "UPDATE " + table + " SET " : ", ") + DbManager::quoted(name) + " = ?";
            values.push_back(value);
        }
    }
    values.push_back(id(c.rowid));
    if (db.run(sql + " WHERE rowid = ?;", values) != 1)
        throw DbError("The row is no longer in " + c.table + ". Load the table again.");
}

void Batch::set(const std::string& table, int64_t rowid, const std::string& column, const QVariant& value) {
    Change c{Change::Kind::Update, table, rowid, {}, {{column, value}}};
    bool found = false;
    db.query("SELECT " + DbManager::quoted(column) + " FROM " + DbManager::quoted(table) + " WHERE rowid = ?;",
             [&](sqlite3_stmt* s) {
                 c.before = {{column, db.value(s, 0)}};
                 found = true;
             }, {id(rowid)});
    if (!found) throw DbError("The row is no longer in " + table + ". Load the table again.");
    write(db, c);
    changes.push_back(std::move(c));
}

int64_t Batch::insert(const std::string& table, const RowValues& values) {
    std::string names, marks;
    std::vector<QVariant> bound;
    for (const auto& [name, value] : values) {
        names += (names.empty() ? "" : ", ") + DbManager::quoted(name);
        marks += marks.empty() ? "?" : ", ?";
        bound.push_back(value);
    }
    db.run("INSERT INTO " + DbManager::quoted(table) +
           (values.empty() ? " DEFAULT VALUES;" : " (" + names + ") VALUES (" + marks + ");"), bound);
    const int64_t rowid = sqlite3_last_insert_rowid(db.handle());
    changes.push_back({Change::Kind::Insert, table, rowid, {}, db.row(table, rowid)});
    return rowid;
}

int64_t Batch::duplicate(const std::string& table, int64_t rowid, const RowValues& replaced) {
    RowValues values = db.row(table, rowid);
    if (values.empty()) throw DbError("The row is no longer in " + table + ". Load the table again.");
    for (auto& [name, value] : values)
        for (const auto& [other, with] : replaced)
            if (name == other) value = with;
    return insert(table, values);
}

void Batch::remove(const std::string& table, int64_t rowid) {
    Change c{Change::Kind::Delete, table, rowid, db.row(table, rowid), {}};
    write(db, c);
    changes.push_back(std::move(c));
}

namespace {

// Made after the step was written, so pushing it writes nothing.
class ChangeCommand : public QUndoCommand {
public:
    ChangeCommand(Editor& editor, const QString& text, std::vector<Change> changes)
        : editor_(editor), changes_(std::move(changes)) { setText(text); }
    void undo() override { replay(false); }
    void redo() override {
        if (written_) written_ = false;
        else replay(true);
    }

private:
    void replay(bool forward) {
        try {
            editor_.replay(changes_, forward);
        } catch (const DbError& e) {
            setObsolete(true);
            emit editor_.failed(QString::fromUtf8(e.what()));
        }
    }
    Editor& editor_;
    std::vector<Change> changes_;
    bool written_ = true;
};

// All of it or nothing.
void in_transaction(DbManager& db, const std::function<void()>& work) {
    db.begin();
    try {
        work();
        db.commit();
    } catch (...) {
        if (!sqlite3_get_autocommit(db.handle())) db.rollback();
        throw;
    }
}

} // namespace

Editor::Editor(DbManager& db, QUndoStack* undo_stack, QObject* parent)
    : QObject(parent), db_(db), undo_stack_(undo_stack) {}

void Editor::replay(const std::vector<Change>& changes, bool forward) {
    std::vector<Change> todo = changes;
    if (!forward) {
        std::reverse(todo.begin(), todo.end());
        for (Change& c : todo) {
            std::swap(c.before, c.after);
            if (c.kind == Change::Kind::Insert) c.kind = Change::Kind::Delete;
            else if (c.kind == Change::Kind::Delete) c.kind = Change::Kind::Insert;
        }
    }
    in_transaction(db_, [&] { for (const Change& c : todo) write(db_, c); });
    emit changed(todo);
}

bool Editor::run(const QString& text, const std::function<void(Batch&)>& step) {
    Batch batch(db_);
    try {
        in_transaction(db_, [&] { step(batch); });
    } catch (const DbError& e) {
        emit failed(QString::fromUtf8(e.what()));
        return false;
    }
    if (batch.changes.empty()) return true;
    undo_stack_->push(new ChangeCommand(*this, text, batch.changes));
    emit changed(batch.changes);
    return true;
}

bool Editor::set(const std::string& table, int64_t rowid, const std::string& column, const QVariant& value) {
    return run(QString("Edit %1.%2").arg(QString::fromStdString(table), QString::fromStdString(column)),
               [&](Batch& b) { b.set(table, rowid, column, value); });
}

std::optional<int64_t> Editor::insert(const std::string& table, const RowValues& values) {
    int64_t rowid = 0;
    if (!run("Add to " + QString::fromStdString(table), [&](Batch& b) { rowid = b.insert(table, values); })) return {};
    return rowid;
}

bool Editor::remove(const std::string& table, const std::vector<int64_t>& rowids) {
    return run(QString("Delete %1 from %2").arg(rowids.size()).arg(QString::fromStdString(table)),
               [&](Batch& b) { for (int64_t r : rowids) b.remove(table, r); });
}

} // namespace cdclient_manager
