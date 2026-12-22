#pragma once
// db_manager.h — Owns the SQLite connection and provides raw query helpers.

#include <QVariant>
#include <sqlite3.h>
#include <string>
#include <vector>
#include <functional>
#include <stdexcept>

namespace cdclient_manager {

class DbError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Owns a single SQLite connection.  Not thread-safe — all calls must be on the
// same thread that called open().
class DbManager {
public:
    DbManager() = default;
    ~DbManager();

    // Open or re-open a database file.  Throws DbError on failure.
    void open(const std::string& path);
    void close();
    bool is_open() const { return db_ != nullptr; }

    const std::string& path() const { return path_; }
    sqlite3* handle() const { return db_; }

    // Execute a statement that returns no rows.  Throws DbError on failure.
    void exec(const std::string& sql);

    // Run one statement with its `?` parameters; an invalid QVariant is NULL. Returns the
    // number of rows it changed. Throws DbError on failure.
    int run(const std::string& sql, const std::vector<QVariant>& values);

    // Call row_cb(stmt) for each result row; returns number of rows visited.
    int query(const std::string& sql,
              std::function<void(sqlite3_stmt*)> row_cb,
              const std::vector<QVariant>& values = {});

    // List all user tables in the database.
    std::vector<std::string> table_names();

    // List column names for a given table.
    std::vector<std::string> column_names(const std::string& table);

    // Begin / commit / rollback a transaction.
    void begin();
    void commit();
    void rollback();

    // A text column. fdb_converter keeps the game's Windows-1252 bytes, other converters write
    // UTF-8; open() finds out which it is, and run() and query() store text the same way.
    QString text(sqlite3_stmt* s, int column) const;
    std::string encoded(const QString& text) const;  // text as the database stores it

    // "name", safe to put in a statement.
    static std::string quoted(const std::string& name);

private:
    sqlite3* db_ = nullptr;
    std::string path_;
    bool is_1252_ = false;
};

} // namespace cdclient_manager
