#pragma once
// compare.h — what differs between two CDClient databases, and the SQL that makes the same
// changes elsewhere.

#include "db_manager.h"

namespace cdclient_manager {

struct RowEdit {
    QVariant key;  // of TableDiff::key
    struct Cell { std::string column; QVariant before, after; };
    std::vector<Cell> cells;
};

struct TableDiff {
    std::string table;
    std::string key;  // the first column, if it is unique on both sides; else empty and
                      // an edited row shows up as one removed and one added
    std::vector<RowEdit> edited;
    std::vector<RowValues> added, removed;
    std::string note;  // set instead when the two tables cannot be compared
};

// Changes from the database at `before_path` to `db`. Tables without changes are left out.
// Throws DbError, also when the two files store text differently.
std::vector<TableDiff> compare(DbManager& db, const std::string& before_path);

// UPDATE, INSERT and DELETE statements, UTF-8.
std::string diff_sql(const std::vector<TableDiff>& diffs);

// Make these changes in the database `batch` writes to. Throws DbError if a row to edit or
// remove is not there.
class Batch;
void apply(Batch& batch, const std::vector<TableDiff>& diffs);

// What an SQL script would change, found by running it on a copy.
std::vector<TableDiff> preview_sql(DbManager& db, const QByteArray& script);

} // namespace cdclient_manager
