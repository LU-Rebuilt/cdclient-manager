#pragma once
// lists.h — ready-made lists that join the tables of a thing: items with their price and slot,
// what can be smashed, what a loot matrix gives. Most follow the views of LEGO's own database
// (named in `about`), with display names and a few columns more.

#include "relations.h"

#include <string>
#include <vector>

namespace cdclient_manager {

struct ListInfo {
    const char *group, *title, *about;
    // A column named "Title@Table" holds a key of that table; its name comes in a column after it.
    const char* sql;
    // Instead of sql, for what SQL cannot find
    struct ListRows (*read)(DbManager& db, Names& names) = nullptr;
    // Columns that can be changed for many rows at once: the title here, and where it is stored. The
    // row is found by the number in the column `key` of the list.
    struct Edit { const char *title, *table, *column, *key; };
    std::vector<Edit> edits = {};
    bool chances = false;  // needs a "Chance %" from the columns Roll, Min, Max, Rarity and the two tables
};
const std::vector<ListInfo>& lists();

struct ListRows {
    struct Column {
        QString title;
        std::string refers;  // the table its number is a key of, or empty
    };
    std::vector<Column> columns;
    std::vector<std::vector<QVariant>> rows;  // an invalid QVariant is NULL
    QString note = {};  // shown with it, e.g. why it is empty
};
// Throws DbError, e.g. for a database of another version that lacks a table or column.
ListRows read_list(DbManager& db, Names& names, const ListInfo& list);

// One draw from a loot table: how likely each item is, in the order given. First a rarity is
// drawn (steps: cumulative chance, rarity), then one of the items that have it, or a lower one when
// none has. The game's server is not public: this is how DarkflameServer does it.
std::vector<double> draw_chances(const std::vector<int>& item_rarities, std::vector<std::pair<double, int>> steps);
// At least one in `min` to `max` draws, which happen with the chance `roll`.
double drop_chance(double roll, int min, int max, double per_draw);

} // namespace cdclient_manager
