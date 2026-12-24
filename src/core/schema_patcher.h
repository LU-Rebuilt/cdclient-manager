#pragma once
// schema_patcher.h — Applies FK constraints and schema migrations to CDClient SQLite.
//
// The CDClient FDB is a flat hash-table database with no referential integrity.
// After conversion to SQLite via fdb_converter, FK constraints and any other
// integrity patches must be added manually.  This module manages that process:
//
//   1. A patch is a named SQL script (stored in the DB itself in _schema_patches).
//   2. Patches are idempotent — re-running them is a no-op if already applied.
//   3. The apply log is stored in _patch_log so you can see what ran and when.
//
// A patch script holds no BEGIN, COMMIT or PRAGMA: apply_patch() runs it in a transaction
// with foreign keys switched off.

#include "db_manager.h"

#include <functional>
#include <string>
#include <vector>
#include <cstdint>

namespace resource_manager {

struct PatchRecord {
    int64_t id = 0;
    std::string name;
    std::string description;
    std::string sql;         // full patch SQL (may be multi-statement)
    bool applied = false;
    std::string applied_at;  // ISO-8601 timestamp, empty if not applied
};

// Result returned by apply_patch().
struct PatchResult {
    bool success = false;
    std::string error;       // empty on success
    std::string name;        // set by apply_all
    size_t new_violations = 0;  // rows that already broke the new relation; they are kept
};

class SchemaPatcher {
public:
    explicit SchemaPatcher(DbManager& db);

    // Ensure the _schema_patches and _patch_log tables exist.
    void init();

    // Register a new patch (or update the SQL of an existing one by name).
    void register_patch(const std::string& name,
                        const std::string& description,
                        const std::string& sql);

    // Return all registered patches with their applied status.
    std::vector<PatchRecord> list_patches();

    // Apply a single patch by name.  No-op if already applied.
    PatchResult apply_patch(const std::string& name);

    // Apply all unapplied patches in registration order. before_each runs before every one,
    // so that SQL made from the current tables can be renewed.
    std::vector<PatchResult> apply_all(const std::function<void()>& before_each = {});

    // Validate FK integrity across all tables; returns list of violation messages.
    std::vector<std::string> check_fk_integrity();

private:
    DbManager& db_;
};

} // namespace resource_manager
