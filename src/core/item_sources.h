#pragma once
// item_sources.h — where players get an item: who drops or sells it, which mission, activity or
// level gives it. Scripts can give items too; the database does not show that.

#include "relations.h"

namespace resource_manager {

struct ItemSource {
    QString how;        // the group: "Smashing", "Shops", ...
    std::string table;  // whose record it is, with its number; empty if it has none
    qlonglong key = 0;
    QString detail;     // e.g. "2 of them, one of 3 to choose from"
    double chance = -1; // of at least one, 0 to 1; below 0: not a matter of chance
};
// The likeliest first within each group. A table this version lacks is left out.
std::vector<ItemSource> item_sources(DbManager& db, qlonglong lot);

// The chance that one roll of each loot matrix gives the item, for those that can.
std::map<qlonglong, double> matrices_with(DbManager& db, qlonglong lot);

// "9.38 %", "under 0.01 %"
QString chance_text(double chance);
// One line of a loot matrix, with the chance of every item of its table in one draw.
struct LootLine {
    double roll = 0;  // whether the line comes at all
    int min = 0, max = 0;  // draws
    std::vector<std::pair<qlonglong, double>> per_draw;
};
std::vector<LootLine> loot_lines(DbManager& db, qlonglong matrix);

// The other way round: what one roll of a loot matrix gives, and how likely, the likeliest first.
std::vector<std::pair<qlonglong, double>> contents_of(DbManager& db, qlonglong matrix);

} // namespace resource_manager
