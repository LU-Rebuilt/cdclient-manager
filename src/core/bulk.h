#pragma once
// bulk.h — changes one column of many rows at once. First the plan, to look at; then one step
// that can be undone.

#include "editor.h"

namespace cdclient_manager {

struct BulkRow {
    std::string table;
    int64_t rowid = 0;
    QString label;  // what the row is about
};

struct BulkOperation {
    enum class Kind { Set, Null, Add, Multiply, Replace } kind = Kind::Set;
    QString value;              // Set: as typed. Add and Multiply: a number. Replace: the text to find
    QString with;               // Replace: what comes in its place
    std::optional<double> least, most;  // of the result of Add and Multiply
};

struct BulkChange {
    BulkRow row;
    QVariant before, after;
};

struct BulkPlan {
    std::string column;
    std::vector<BulkChange> changes;  // only rows that would change
    int same = 0;                     // have the result already
    int unset = 0;                    // have no value to calculate with
};
// A row given twice counts once. Whole numbers are rounded. Throws DbError if the operation does
// not fit the column, or a result does not fit the game's numbers.
BulkPlan plan_bulk(DbManager& db, const std::vector<BulkRow>& rows, const std::string& column, const BulkOperation& operation);
bool apply_bulk(Editor& editor, const BulkPlan& plan, const QString& name);

} // namespace cdclient_manager
