#include "db_manager.h"

#include <stdexcept>

namespace cdclient_manager {

DbManager::~DbManager() {
    close();
}

void DbManager::open(const std::string& path) {
    close();
    int rc = sqlite3_open(path.c_str(), &db_);
    if (rc != SQLITE_OK) {
        std::string msg = sqlite3_errmsg(db_);
        sqlite3_close(db_);
        db_ = nullptr;
        throw DbError("sqlite3_open: " + msg);
    }
    path_ = path;
    // Enable FK constraints — SQLite disables them by default.
    exec("PRAGMA foreign_keys = ON;");
    // WAL mode for better concurrent read performance.
    exec("PRAGMA journal_mode = WAL;");
}

void DbManager::close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
        path_.clear();
    }
}

void DbManager::exec(const std::string& sql) {
    char* errmsg = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        std::string msg = errmsg ? errmsg : "unknown error";
        sqlite3_free(errmsg);
        throw DbError("exec: " + msg + "\nSQL: " + sql);
    }
}

std::string DbManager::quoted(const std::string& name) {
    std::string out = "\"";
    for (char c : name) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + '"';
}

static sqlite3_stmt* prepare(sqlite3* db, const std::string& sql, const std::vector<QVariant>& values) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        throw DbError(std::string("prepare: ") + sqlite3_errmsg(db) + "\nSQL: " + sql);
    for (size_t i = 0; i < values.size(); ++i) {
        const QVariant& v = values[i];
        const int n = static_cast<int>(i) + 1;
        switch (v.typeId()) {
            case QMetaType::UnknownType: sqlite3_bind_null(stmt, n); break;
            case QMetaType::Bool:
            case QMetaType::Int:
            case QMetaType::LongLong: sqlite3_bind_int64(stmt, n, v.toLongLong()); break;
            case QMetaType::Double: sqlite3_bind_double(stmt, n, v.toDouble()); break;
            default: {
                const QByteArray text = v.toString().toUtf8();
                sqlite3_bind_text(stmt, n, text.constData(), static_cast<int>(text.size()), SQLITE_TRANSIENT);
            }
        }
    }
    return stmt;
}

int DbManager::run(const std::string& sql, const std::vector<QVariant>& values) {
    sqlite3_stmt* stmt = prepare(db_, sql, values);
    const int rc = sqlite3_step(stmt);
    const std::string error = sqlite3_errmsg(db_);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) throw DbError(error);
    return sqlite3_changes(db_);
}

int DbManager::query(const std::string& sql,
                     std::function<void(sqlite3_stmt*)> row_cb,
                     const std::vector<QVariant>& values) {
    sqlite3_stmt* stmt = prepare(db_, sql, values);
    int rc;

    int rows = 0;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        row_cb(stmt);
        ++rows;
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE)
        throw DbError(std::string("step: ") + sqlite3_errmsg(db_));
    return rows;
}

std::vector<std::string> DbManager::table_names() {
    std::vector<std::string> names;
    query(
        "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name;",
        [&](sqlite3_stmt* s) {
            names.emplace_back(
                reinterpret_cast<const char*>(sqlite3_column_text(s, 0)));
        });
    return names;
}

std::vector<std::string> DbManager::column_names(const std::string& table) {
    std::vector<std::string> cols;
    query("PRAGMA table_info(" + quoted(table) + ");",
          [&](sqlite3_stmt* s) {
              cols.emplace_back(
                  reinterpret_cast<const char*>(sqlite3_column_text(s, 1)));
          });
    return cols;
}

void DbManager::begin()    { exec("BEGIN;"); }
void DbManager::commit()   { exec("COMMIT;"); }
void DbManager::rollback() { exec("ROLLBACK;"); }

} // namespace cdclient_manager
