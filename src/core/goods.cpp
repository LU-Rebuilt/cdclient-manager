#include "goods.h"

#include <algorithm>

namespace resource_manager {

qlonglong free_number(DbManager& db, const std::string& table, const std::string& column) {
    const std::string c = DbManager::quoted(column);
    qlonglong end = 0;
    bool done = false;
    db.query("SELECT DISTINCT " + c + " FROM " + DbManager::quoted(table) + " WHERE " + c + " > 0 ORDER BY 1;", [&](sqlite3_stmt* s) {
        const qlonglong k = sqlite3_column_int64(s, 0);
        done |= end > 0 && k - end > 5000;
        if (!done) end = k;
    });
    return end + 1;
}

std::vector<Good> goods_of(DbManager& db, qlonglong matrix) {
    std::vector<Good> out;
    if (matrix <= 0) return out;
    db.query("SELECT t.itemid, t.rowid, NOT EXISTS (SELECT 1 FROM LootMatrix o WHERE o.LootTableIndex=t.LootTableIndex AND o.LootMatrixIndex<>?1)"
             " FROM LootTable t WHERE t.LootTableIndex IN (SELECT LootTableIndex FROM LootMatrix WHERE LootMatrixIndex=?1) ORDER BY t.sortPriority, t.rowid;",
             [&](sqlite3_stmt* s) { out.push_back({sqlite3_column_int64(s, 0), sqlite3_column_int64(s, 1), sqlite3_column_int(s, 2) != 0}); }, {matrix});
    return out;
}

int users_of_matrix(DbManager& db, qlonglong matrix) {
    int out = 0;
    for (const auto& [table, column] : {std::pair{"VendorComponent", "LootMatrixIndex"}, {"DestructibleComponent", "LootMatrixIndex"}, {"PackageComponent", "LootMatrixIndex"},
                                        {"SmashableComponent", "LootMatrixIndex"}, {"ActivityRewards", "LootMatrixIndex"}, {"SmashableChain", "lootMatrixID"}})
        if (db.has_table(table)) out += db.first(std::string("SELECT COUNT(*) FROM ") + table + " WHERE " + column + "=?;", {matrix}).toInt();
    return out;
}

static qlonglong own_table(Batch& b, qlonglong matrix) {
    const qlonglong table = free_number(b.db, "LootTableIndex", "LootTableIndex");
    b.insert("LootTableIndex", {{"LootTableIndex", table}});
    // Like most shops. The rarity counts for nothing when everything is shown
    const QVariant rarity = b.db.first("SELECT RarityTableIndex FROM RarityTableIndex ORDER BY RarityTableIndex<>4, RarityTableIndex LIMIT 1;");
    b.insert("LootMatrix", {{"LootMatrixIndex", matrix}, {"LootTableIndex", table}, {"RarityTableIndex", rarity}, {"percent", 1.0}, {"minToDrop", 1}, {"maxToDrop", 0},
                            {"id", free_number(b.db, "LootMatrix", "id")}});
    return table;
}

qlonglong new_goods(Batch& b, qlonglong from) {
    const qlonglong matrix = free_number(b.db, "LootMatrixIndex", "LootMatrixIndex");
    b.insert("LootMatrixIndex", {{"LootMatrixIndex", matrix}, {"inNpcEditor", 0}});
    std::vector<int64_t> rows;
    if (from > 0) b.db.query("SELECT rowid FROM LootMatrix WHERE LootMatrixIndex=? ORDER BY rowid;", [&](sqlite3_stmt* s) { rows.push_back(sqlite3_column_int64(s, 0)); }, {from});
    for (int64_t row : rows) b.duplicate("LootMatrix", row, {{"LootMatrixIndex", matrix}, {"id", free_number(b.db, "LootMatrix", "id")}});
    own_table(b, matrix);
    return matrix;
}

void add_good(Batch& b, qlonglong matrix, qlonglong item) {
    for (const Good& g : goods_of(b.db, matrix))
        if (g.item == item) throw DbError("That is sold here already.");
    const QVariant found = b.db.first("SELECT m.LootTableIndex FROM LootMatrix m WHERE m.LootMatrixIndex=?1 AND (m.minToDrop=0 OR m.maxToDrop=0)"
                                      " AND NOT EXISTS (SELECT 1 FROM LootMatrix o WHERE o.LootTableIndex=m.LootTableIndex AND o.LootMatrixIndex<>?1) ORDER BY m.rowid DESC LIMIT 1;", {matrix});
    const qlonglong table = found.isValid() ? found.toLongLong() : own_table(b, matrix);
    b.insert("LootTable", {{"itemid", item}, {"LootTableIndex", table}, {"id", free_number(b.db, "LootTable", "id")}, {"MissionDrop", 0}, {"sortPriority", 0}});
}

} // namespace resource_manager
