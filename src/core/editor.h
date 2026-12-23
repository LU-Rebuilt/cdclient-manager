#pragma once
// editor.h — every change to the database goes through here, so all of them can be undone.
//
// A change names its row by rowid, because CDClient tables have no primary key and may hold
// NULLs and duplicates. Several changes can be one step: they are written in one transaction,
// all or none, and undone together.

#include "db_manager.h"

#include <QObject>
#include <QUndoStack>
#include <functional>
#include <optional>

namespace cdclient_manager {

struct Change {
    enum class Kind { Update, Insert, Delete } kind;
    std::string table;
    int64_t rowid;
    RowValues before, after;  // Update: the changed columns only
};

// Collects the changes of one step. Every function throws DbError if it cannot be done.
class Batch {
public:
    explicit Batch(DbManager& db) : db(db) {}

    void set(const std::string& table, int64_t rowid, const std::string& column, const QVariant& value);
    // Columns that are not given become NULL. Returns the new rowid.
    int64_t insert(const std::string& table, const RowValues& values);
    int64_t duplicate(const std::string& table, int64_t rowid, const RowValues& replaced = {});
    void remove(const std::string& table, int64_t rowid);

    DbManager& db;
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

    DbManager& db() { return db_; }

    // For the undo stack.
    void replay(const std::vector<Change>& changes, bool forward);

signals:
    // Changes that were made, undone or redone. Undone ones arrive the way they were applied:
    // an undone Insert as a Delete, last change first.
    void changed(const std::vector<cdclient_manager::Change>& changes);
    void failed(const QString& message);

private:
    DbManager& db_;
    QUndoStack* undo_stack_;
};

} // namespace cdclient_manager
