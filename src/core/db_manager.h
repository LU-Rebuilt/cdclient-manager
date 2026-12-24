#pragma once
// db_manager.h — Owns the SQLite connection and provides raw query helpers.

#include <QVariant>
#include <sqlite3.h>
#include <string>
#include <vector>
#include <functional>
#include <utility>
#include <stdexcept>

namespace resource_manager {

// One column of a table. FDB has whole numbers, 32-bit floats and text.
struct ColumnInfo {
    enum class Kind { Integer, Real, Text, Other };
    enum class Size { Int32, Bool, Int64 };  // of an Integer
    std::string name;
    Kind kind;
    Size size = Size::Int32;
};

// Named values of a row; an invalid QVariant is NULL.
using RowValues = std::vector<std::pair<std::string, QVariant>>;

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
    // working: this is the database being edited (foreign keys on, write-ahead log). Off for
    // files that are only looked at.
    void open(const std::string& path, bool working = true);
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

    std::vector<ColumnInfo> columns(const std::string& table);
    bool has_table(const std::string& table);

    // A result column: qlonglong, double, QString, QByteArray or invalid (NULL).
    QVariant value(sqlite3_stmt* s, int column) const;
    // Every column of one row; empty if it is not there.
    RowValues row(const std::string& table, int64_t rowid);
    // The first column of the first result row.
    QVariant first(const std::string& sql, const std::vector<QVariant>& values = {});

    // A value as shown, and what the user typed as a value. An empty text is NULL in a number
    // column. Throws DbError if it is not a number.
    static QString display(const QVariant& value);
    static QVariant from_text(const ColumnInfo& column, const QString& text);

    // The copy made before the first edit, beside it: "<name>.before-edits.sqlite".
    static std::string backup_path(const std::string& path);

    // Copy the database as it is now, row numbers included.
    void copy_to(const std::string& path);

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
    bool is_1252() const { return is_1252_; }
    static QByteArray to_1252(const QString& text);  // throws DbError for other letters

    // "name", safe to put in a statement.
    static std::string quoted(const std::string& name);

private:
    sqlite3* db_ = nullptr;
    std::string path_;
    bool is_1252_ = false;
};

} // namespace resource_manager
