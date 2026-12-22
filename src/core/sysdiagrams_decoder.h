#pragma once
// sysdiagrams_decoder.h — Decode the sysdiagrams blob stored in CDClient SQLite.
//
// SQL Server Management Studio stores ER diagram data as a base64-encoded OLE2
// Compound Document in the sysdiagrams.definition column.  This decoder extracts:
//
//   - FkRelationship  — FK name, parent table (PK side), child table (FK side),
//                       and the shared column name inferred from the schema.
//   - TableLayout     — diagram X/Y position of each table box (in SSMS units,
//                       ~1/100 mm), useful for laying out the diagram view.
//
// The OLE2 container holds several streams:
//   'f'  — ASCII text; contains "Relationship 'FK_...' between 'A' and 'B'" strings.
//   'o'  — binary layout; each table record starts with magic 0x12344321 followed
//          by X (int32), Y (int32) at offsets +8/+12, then the table name (UTF-16-LE
//          null-terminated) at offset +28.
//   'DSREF-SCHEMA-CONTENTS' — UTF-16-LE; connection string + table list.
//
// Column name resolution: SQLite has no FK metadata after fdb_converter, so we
// query the live DB to find the shared column name between parent and child.

#include "db_manager.h"

#include <string>
#include <vector>
#include <cstdint>

namespace cdclient_manager {

struct FkRelationship {
    std::string fk_name;     // e.g. "FK_BehaviorParameter_BehaviorTemplate"
    std::string parent;      // PK table  e.g. "BehaviorTemplate"
    std::string child;       // FK table  e.g. "BehaviorParameter"
    std::string column;      // shared column name resolved from live schema
};

struct TableLayout {
    std::string name;
    int32_t x = 0;  // SSMS diagram units (~1/100 mm)
    int32_t y = 0;
};

struct DiagramData {
    std::vector<FkRelationship> fks;
    std::vector<TableLayout>    layouts;
    std::string                 error;  // non-empty if decode failed
};

// Decode the sysdiagrams blob and resolve column names against `db`.
// Returns an empty DiagramData (with error set) if the table is missing or
// the blob is malformed.
DiagramData decode_sysdiagrams(DbManager& db);

// Generate the SQL patch text for a single FK relationship.
// Uses the SQLite "recreate table with FK" pattern since SQLite does not
// support ALTER TABLE ADD CONSTRAINT.
// Returns empty string if the column cannot be resolved.
std::string fk_patch_sql(const FkRelationship& fk, DbManager& db);

} // namespace cdclient_manager
