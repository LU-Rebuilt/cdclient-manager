#pragma once
// editor.h — every change to the database goes through here, so all of them can be undone.
//
// A change names its row by rowid, because CDClient tables have no primary key and may hold
// NULLs and duplicates. Several changes can be one step: they are written in one transaction,
// all or none, and undone together.

#include "db_manager.h"
#include "locale_file.h"

#include <QObject>
#include <QUndoStack>
#include <functional>
#include <optional>

namespace resource_manager {

struct Change {
    enum class Kind { Update, Insert, Delete, Text, File } kind;
    std::string table;        // Text: the phrase ID in locale.xml. File: "res/..."
    int64_t rowid;
    RowValues before, after;  // Update: the changed columns only. Text: the language; invalid = none
};

// Collects the changes of one step. Every function throws DbError if it cannot be done.
class Batch {
public:
    explicit Batch(DbManager& db, LocaleFile* locale = nullptr) : db(db), locale(locale) {}

    void set(const std::string& table, int64_t rowid, const std::string& column, const QVariant& value);
    // Columns that are not given become NULL. Returns the new rowid.
    int64_t insert(const std::string& table, const RowValues& values);
    int64_t duplicate(const std::string& table, int64_t rowid, const RowValues& replaced = {});
    void remove(const std::string& table, int64_t rowid);
    // The game's text. A null one takes it out.
    void set_text(const QString& phrase, const QString& language, const QString& text);
    // A file of the unpacked client, "res/...", as it should be. The client's own stays in
    // client_mods, and what is kept of the new one is what ClientMods calls the own version.
    void put_file(const QString& path, const QByteArray& bytes);
    // Every text of one row, for another row, in all languages.
    void copy_texts(const std::string& table, qlonglong from, qlonglong to);

    DbManager& db;
    LocaleFile* locale = nullptr;
    std::vector<Change> changes;
};

class Editor : public QObject {
    Q_OBJECT
public:
    Editor(DbManager& db, QUndoStack* undo_stack, QObject* parent = nullptr);

    // Do one step. On failure nothing is changed, failed() is sent and false returned.
    bool run(const QString& text, const std::function<void(Batch&)>& step);

    // One cell, or one row.
    bool set(const std::string& table, int64_t rowid, const std::string& column, const QVariant& value);
    std::optional<int64_t> insert(const std::string& table, const RowValues& values);
    bool remove(const std::string& table, const std::vector<int64_t>& rowids);

    bool set_text(const QString& phrase, const QString& language, const QString& text);

    DbManager& db() { return db_; }
    void set_locale(LocaleFile* locale) { locale_ = locale; }

    // For the undo stack.
    void replay(const std::vector<Change>& changes, bool forward);

signals:
    // Changes that were made, undone or redone. Undone ones arrive the way they were applied:
    // an undone Insert as a Delete, last change first.
    void changed(const std::vector<resource_manager::Change>& changes);
    void failed(const QString& message);

private:
    // All of it or nothing, in the database, in locale.xml and in files. done: what was made so far.
    void together(const std::function<void()>& work, const std::vector<Change>& done);
    void write(const Change& change);

    DbManager& db_;
    LocaleFile* locale_ = nullptr;
    QUndoStack* undo_stack_;
};

} // namespace resource_manager
