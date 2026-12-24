#pragma once
// goods.h — what a shop sells, as one list of items.
//
// A shop names a LootMatrixIndex; its rows in LootMatrix each name a LootTableIndex, and the rows
// of that in LootTable are the items. With 0 as the least or the most number a shop shows them all.
// Shops often share tables with each other, so an item is only added to and taken from a table
// that nothing else uses.

#include "editor.h"

#include <optional>
#include <vector>

namespace resource_manager {

// The lowest number above all used ones. A few objects have numbers far above all others: where
// more than 5000 are free, it goes on below them.
qlonglong free_number(DbManager& db, const std::string& table, const std::string& column);

struct Good {
    qlonglong item = 0;
    int64_t row = 0;    // in LootTable
    bool own = false;   // no other shop, enemy or package has this table
};
std::vector<Good> goods_of(DbManager& db, qlonglong matrix);
int users_of_matrix(DbManager& db, qlonglong matrix);  // shops, enemies, packages, rewards

// A new list with one empty table of its own. from: starts with everything that list has.
qlonglong new_goods(Batch& batch, qlonglong from = 0);
void add_good(Batch& batch, qlonglong matrix, qlonglong item);

} // namespace resource_manager
