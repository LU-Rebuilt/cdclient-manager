#pragma once
// sysdiagrams_decoder.h — Decode the sysdiagrams blob stored in CDClient SQLite.
//
// SQL Server Management Studio stores ER diagram data as a base64-encoded OLE2
// Compound Document in the sysdiagrams.definition column.  This decoder extracts:
//
//   - FkRelationship  — FK name, parent table (PK side), child table (FK side),
//                       and the columns, inferred from the schema.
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

namespace resource_manager {

struct FkRelationship {
    std::string fk_name;     // e.g. "FK_BehaviorParameter_BehaviorTemplate"
    std::string parent;      // PK table  e.g. "BehaviorTemplate"
    std::string child;       // FK table  e.g. "BehaviorParameter"
    std::string column;         // in the child; empty if not known
    std::string parent_column;  // the parent's column it refers to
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

// The SQL that adds one relation, for SchemaPatcher (which adds the transaction). SQLite
// cannot add a relation to a table, so the table is made again from its current definition.
// Empty if the column is not known or the relation is already there.
std::string fk_patch_sql(const FkRelationship& fk, DbManager& db);

// Register the diagram's relations that are not in the database yet, with SQL that fits the
// tables as they are now. Call it again after each applied patch. Returns how many.
class SchemaPatcher;
int register_fk_patches(DbManager& db, SchemaPatcher& patcher);

} // namespace resource_manager
