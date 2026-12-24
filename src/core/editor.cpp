#include "editor.h"
#include "client_files.h"
#include "client_mods.h"

#include <QFile>
#include <QFileInfo>
#include <QUndoCommand>
#include <algorithm>

namespace resource_manager {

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

static ClientMods client_of(DbManager& db) {
    const QString res = res_folder(db.path());
    if (res.isEmpty()) throw DbError("The client's res folder is not known: choose it in the Preview tab of any object.");
    return ClientMods(QFileInfo(res).absolutePath());
}

static void write_file(DbManager& db, const std::string& path, const QVariant& own) {
    client_of(db).set_own(QString::fromStdString(path), own.isValid() ? std::optional(own.toByteArray()) : std::nullopt);
}

void Batch::put_file(const QString& path, const QByteArray& bytes) {
    ClientMods client = client_of(db);
    auto value = [](const std::optional<QByteArray>& b) { return b ? QVariant(*b) : QVariant(); };
    const auto before = client.own(path);
    const QByteArray after = client.own_version(path, bytes);
    if (before && *before == after) return;
    client.set_own(path, after);
    changes.push_back({Change::Kind::File, path.toStdString(), 0, {{"file", value(before)}}, {{"file", after}}});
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

void Batch::set_text(const QString& phrase, const QString& language, const QString& text) {
    if (!locale || !locale->is_loaded()) throw DbError("No locale.xml is loaded. Choose one with File > Load game text.");
    const QString old = locale->text(phrase, language);
    if (old == text && old.isNull() == text.isNull()) return;
    auto value = [](const QString& t) { return t.isNull() ? QVariant() : QVariant(t); };
    locale->set(phrase, language, text);
    changes.push_back({Change::Kind::Text, phrase.toStdString(), 0, {{language.toStdString(), value(old)}},
                       {{language.toStdString(), value(text)}}});
}

void Batch::copy_texts(const std::string& table, qlonglong from, qlonglong to) {
    if (!locale || !locale->is_loaded()) return;
    for (const PhraseKind& kind : phrase_kinds()) {
        if (table != kind.table) continue;
        for (const QString& language : locale->languages())
            if (const QString text = locale->text(phrase_id(kind, from), language); !text.isNull())
                set_text(phrase_id(kind, to), language, text);
    }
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

} // namespace

Editor::Editor(DbManager& db, QUndoStack* undo_stack, QObject* parent)
    : QObject(parent), db_(db), undo_stack_(undo_stack) {}

void Editor::together(const std::function<void()>& work, const std::vector<Change>& done) {
    const std::string text = locale_ && locale_->is_loaded() ? locale_->content() : std::string();
    db_.begin();
    try {
        work();
        if (!text.empty() && locale_->content() != text) locale_->save();
        db_.commit();
    } catch (...) {
        if (!sqlite3_get_autocommit(db_.handle())) db_.rollback();
        if (!text.empty() && locale_->content() != text) locale_->restore(text);
        for (auto c = done.rbegin(); c != done.rend(); ++c)
            if (c->kind == Change::Kind::File)
                try { write_file(db_, c->table, c->before.front().second); } catch (const DbError&) {}  // the first error says more
        throw;
    }
}

void Editor::write(const Change& c) {
    if (c.kind == Change::Kind::File) return write_file(db_, c.table, c.after.front().second);
    if (c.kind != Change::Kind::Text) return resource_manager::write(db_, c);
    if (!locale_) throw DbError("No locale.xml is loaded.");
    const auto& [language, text] = c.after.front();
    locale_->set(QString::fromStdString(c.table), QString::fromStdString(language), text.isValid() ? text.toString() : QString());
}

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
    std::vector<Change> done;
    together([&] {
        for (const Change& c : todo) {
            write(c);
            if (c.kind == Change::Kind::File) done.push_back(c);
        }
    }, done);
    emit changed(todo);
}

bool Editor::run(const QString& text, const std::function<void(Batch&)>& step) {
    Batch batch(db_, locale_);
    try {
        together([&] { step(batch); }, batch.changes);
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

bool Editor::set_text(const QString& phrase, const QString& language, const QString& text) {
    return run("Edit text " + phrase, [&](Batch& b) { b.set_text(phrase, language, text); });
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

} // namespace resource_manager
