#pragma once
// uses.h — every row that names a thing by its number, whatever the column is called.

#include "number_files.h"
#include "relations.h"

#include <QString>
#include <QStringList>
#include <vector>

namespace resource_manager {

struct Use {
    std::string table, column;  // the cell that names it
    int64_t rowid = 0;
    QString value;              // of that cell
    std::string owner;          // what the row belongs to: the table of the thing, or empty
    qlonglong key = 0;
    QString title;              // its name and number
};
// parent: the table of the thing, as in parents(). Its own rows do not count.
std::vector<Use> uses_of(DbManager& db, Names& names, const std::string& parent, qlonglong number);

// The skills that run a behavior, themselves or by way of other behaviors.
std::vector<qlonglong> skills_with_behavior(DbManager& db, qlonglong behavior);

// The scripts, zones and triggers of an unpacked client. changed: it can only mean this thing.
std::vector<NumberUse> file_uses(const QString& res, const std::string& parent, qlonglong number);

} // namespace resource_manager
