#include "schema_patcher.h"

#include <sstream>

namespace resource_manager {

SchemaPatcher::SchemaPatcher(DbManager& db) : db_(db) {}

void SchemaPatcher::init() {
    db_.exec(R"(
        CREATE TABLE IF NOT EXISTS _schema_patches (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            name        TEXT    NOT NULL UNIQUE,
            description TEXT    NOT NULL DEFAULT '',
            sql         TEXT    NOT NULL,
            created_at  TEXT    NOT NULL DEFAULT (datetime('now'))
        );
    )");
    db_.exec(R"(
        CREATE TABLE IF NOT EXISTS _patch_log (
            id          INTEGER PRIMARY KEY AUTOINCREMENT,
            patch_name  TEXT    NOT NULL,
            applied_at  TEXT    NOT NULL DEFAULT (datetime('now')),
            success     INTEGER NOT NULL,  -- 1 = ok, 0 = failed
            error       TEXT    NOT NULL DEFAULT ''
        );
    )");
}

void SchemaPatcher::register_patch(const std::string& name,
                                   const std::string& description,
                                   const std::string& sql) {
    sqlite3_stmt* stmt = nullptr;
    const char* upsert = R"(
        INSERT INTO _schema_patches (name, description, sql)
            VALUES (?, ?, ?)
        ON CONFLICT(name) DO UPDATE SET
            description = excluded.description,
            sql         = excluded.sql;
    )";
    int rc = sqlite3_prepare_v2(db_.handle(), upsert, -1, &stmt, nullptr);
    if (rc != SQLITE_OK)
        throw DbError(std::string("register_patch prepare: ") + sqlite3_errmsg(db_.handle()));
    sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, description.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, sql.c_str(), -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE)
        throw DbError(std::string("register_patch step: ") + sqlite3_errmsg(db_.handle()));
}

std::vector<PatchRecord> SchemaPatcher::list_patches() {
    std::vector<PatchRecord> patches;
    db_.query(R"(
        SELECT p.id, p.name, p.description, p.sql,
               MAX(l.success) AS applied,
               MAX(l.applied_at) AS applied_at
        FROM _schema_patches p
        LEFT JOIN _patch_log l ON l.patch_name = p.name AND l.success = 1
        GROUP BY p.id
        ORDER BY p.id;
    )",
    [&](sqlite3_stmt* s) {
        PatchRecord r;
        r.id          = sqlite3_column_int64(s, 0);
        r.name        = reinterpret_cast<const char*>(sqlite3_column_text(s, 1));
        r.description = reinterpret_cast<const char*>(sqlite3_column_text(s, 2));
        r.sql         = reinterpret_cast<const char*>(sqlite3_column_text(s, 3));
        r.applied     = sqlite3_column_int(s, 4) == 1;
        if (sqlite3_column_type(s, 5) != SQLITE_NULL)
            r.applied_at = reinterpret_cast<const char*>(sqlite3_column_text(s, 5));
        patches.push_back(std::move(r));
    });
    return patches;
}

PatchResult SchemaPatcher::apply_patch(const std::string& name) {
    bool already = false;
    db_.query("SELECT 1 FROM _patch_log WHERE patch_name = ? AND success = 1 LIMIT 1;",
              [&](sqlite3_stmt*) { already = true; }, {QString::fromStdString(name)});
    if (already)
        return {true, ""};

    // Fetch the SQL.
    std::string patch_sql;
    {
        sqlite3_stmt* sel = nullptr;
        sqlite3_prepare_v2(db_.handle(),
            "SELECT sql FROM _schema_patches WHERE name = ?;",
            -1, &sel, nullptr);
        sqlite3_bind_text(sel, 1, name.c_str(), -1, SQLITE_TRANSIENT);
        int rc = sqlite3_step(sel);
        if (rc == SQLITE_ROW)
            patch_sql = reinterpret_cast<const char*>(sqlite3_column_text(sel, 0));
        sqlite3_finalize(sel);
    }
    if (patch_sql.empty())
        return {false, "Patch not found: " + name};

    // Relations are off while tables are made again. That can only be set outside a transaction.
    PatchResult result;
    try {
        const size_t before = check_fk_integrity().size();
        db_.exec("PRAGMA foreign_keys = OFF;");
        db_.begin();
        db_.exec(patch_sql);
        db_.commit();
        result.success = true;
        const size_t after = check_fk_integrity().size();
        if (after > before) result.new_violations = after - before;
    } catch (const DbError& e) {
        if (!sqlite3_get_autocommit(db_.handle())) db_.rollback();
        result.success = false;
        result.error   = e.what();
    }
    db_.exec("PRAGMA foreign_keys = ON;");

    // Record the outcome.
    sqlite3_stmt* log = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "INSERT INTO _patch_log (patch_name, success, error) VALUES (?, ?, ?);",
        -1, &log, nullptr);
    sqlite3_bind_text(log, 1, name.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int (log, 2, result.success ? 1 : 0);
    sqlite3_bind_text(log, 3, result.error.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_step(log);
    sqlite3_finalize(log);

    return result;
}

std::vector<PatchResult> SchemaPatcher::apply_all(const std::function<void()>& before_each) {
    std::vector<PatchResult> results;
    for (const auto& p : list_patches()) {
        if (p.applied) continue;
        if (before_each) before_each();
        results.push_back(apply_patch(p.name));
        results.back().name = p.name;
    }
    return results;
}

std::vector<std::string> SchemaPatcher::check_fk_integrity() {
    std::vector<std::string> violations;
    db_.query("PRAGMA foreign_key_check;", [&](sqlite3_stmt* s) {
        std::string table  = reinterpret_cast<const char*>(sqlite3_column_text(s, 0));
        int64_t row_id     = sqlite3_column_int64(s, 1);
        std::string parent = reinterpret_cast<const char*>(sqlite3_column_text(s, 2));
        int fk_idx         = sqlite3_column_int(s, 3);
        std::ostringstream msg;
        msg << table << " rowid=" << row_id
            << " violates FK[" << fk_idx << "] -> " << parent;
        violations.push_back(msg.str());
    });
    return violations;
}

} // namespace resource_manager
