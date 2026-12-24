#pragma once
// db_mods.h — which mods were merged into the open database, so that one can be taken out again or
// give way to a newer version. Kept in the database itself, in a table of this program: _mods.
//
// Each has the package as it went in: with the numbers its things got here, and with the values
// that were in this database before.

#include "editor.h"
#include "package.h"

#include <QStringList>

namespace resource_manager {

struct DbMod {
    int64_t row = 0;
    ModPackage package;                                      // without its files
    std::map<std::string, std::map<qlonglong, qlonglong>> numbers;  // of its things: in the package, here
    QString merged;                                          // when
};
std::vector<DbMod> db_mods(DbManager& db);  // in the order they came
void prepare_mods(DbManager& db);           // makes the table; not part of an undo step

// Before the changes are made: what the package will replace here. `packages` in their order, each
// with the numbers it gets.
void record_mods(Batch& batch, const std::vector<std::pair<ModPackage, Numbers>>& packages);

// Its rows go, cells and texts get the values from before, removed rows come back. What was changed
// since by hand or by another mod stays as it is, and is named in the result.
struct TakenOut { int rows = 0, texts = 0; QStringList kept; };
TakenOut take_out(Batch& batch, const QString& name);

} // namespace resource_manager
