#pragma once
// publish_check.h — everything that should be right before a mod goes to others, in one go. Only what
// the changes since the backup brought: the game's own data has many of these faults too.

#include "relations.h"

#include <functional>

namespace resource_manager {

// References that lead nowhere, by the column that has them.
struct BrokenReferences {
    QString title;
    std::string table;
    struct Row { qlonglong rowid; QVariant value, first; bool fresh; };  // first: the row's first column
    std::vector<Row> rows;
    int fresh() const;
};
// old: tells what is new; nullptr: nothing is.
std::vector<BrokenReferences> broken_references(DbManager& db, DbManager* old);

struct Finding {
    enum class Level { Wrong, Look, Note } level = Level::Wrong;
    QString what, text;     // what: the same for all of one kind
    std::string table;      // where to go: a thing by its number, or a row
    qlonglong key = -1, rowid = -1;
};
// before: the database as it was. step: told what comes next. Throws DbError if `before` cannot be read.
std::vector<Finding> check_before_publishing(DbManager& db, Names& names, const std::string& before, const std::function<void(const QString&)>& step = {});

} // namespace resource_manager
