#pragma once
// fdb_files.h — the game's own .fdb files: open one as SQLite, and write one back.

#include "db_manager.h"

namespace resource_manager {

// Throws DbError.
void fdb_to_sqlite(const std::string& fdb_path, const std::string& sqlite_path);

// Everything but this program's own tables. Text is written in Windows-1252, as the game
// reads it, whatever the database holds.
void write_fdb(DbManager& db, const std::string& fdb_path);

} // namespace resource_manager
