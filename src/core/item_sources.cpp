#include "item_sources.h"
#include "lists.h"

#include <QRegularExpression>
#include <algorithm>

namespace resource_manager {

std::map<qlonglong, double> matrices_with(DbManager& db, qlonglong lot) {
    std::map<qlonglong, std::vector<std::pair<double, int>>> steps;
    db.query("SELECT RarityTableIndex, randmax, rarity FROM RarityTable;", [&](sqlite3_stmt* s) {
        steps[sqlite3_column_int64(s, 0)].push_back({sqlite3_column_double(s, 1), sqlite3_column_int(s, 2)});
    });
    // The items of every loot table it is in
    struct Table { std::vector<int> rarities; std::vector<size_t> mine; };
    std::map<qlonglong, Table> tables;
    db.query("SELECT t.LootTableIndex, t.itemid, i.rarity FROM LootTable t LEFT JOIN (SELECT c.id AS lot, x.rarity FROM ComponentsRegistry c"
             " JOIN ItemComponent x ON x.id=c.component_id WHERE c.component_type=11) i ON i.lot=t.itemid"
             " WHERE t.LootTableIndex IN (SELECT LootTableIndex FROM LootTable WHERE itemid=?) ORDER BY t.rowid;",
             [&](sqlite3_stmt* s) {
                 Table& t = tables[sqlite3_column_int64(s, 0)];
                 if (sqlite3_column_int64(s, 1) == lot) t.mine.push_back(t.rarities.size());
                 t.rarities.push_back(sqlite3_column_int(s, 2));
             }, {lot});

    std::map<qlonglong, double> none;  // the chance to get nothing
    db.query("SELECT LootMatrixIndex, LootTableIndex, RarityTableIndex, percent, minToDrop, maxToDrop FROM LootMatrix"
             " WHERE LootTableIndex IN (SELECT LootTableIndex FROM LootTable WHERE itemid=?);",
             [&](sqlite3_stmt* s) {
                 const Table& t = tables[sqlite3_column_int64(s, 1)];
                 const auto draws = draw_chances(t.rarities, steps[sqlite3_column_int64(s, 2)]);
                 double per_draw = 0;
                 for (size_t i : t.mine) per_draw += draws[i];
                 const double chance = drop_chance(sqlite3_column_double(s, 3), sqlite3_column_int(s, 4), sqlite3_column_int(s, 5), std::min(per_draw, 1.0));
                 none.try_emplace(sqlite3_column_int64(s, 0), 1.0).first->second *= 1 - chance;
             }, {lot});
    for (auto& [matrix, chance] : none) chance = 1 - chance;
    return none;
}

QString chance_text(double chance) {
    const double percent = chance * 100;
    return percent > 0 && percent < 0.01 ? "under 0.01 %" : QString::number(percent, 'f', percent < 10 ? 2 : 1) + " %";
}

std::vector<LootLine> loot_lines(DbManager& db, qlonglong matrix) {
    std::vector<LootLine> out;
    std::vector<std::pair<qlonglong, qlonglong>> tables;  // the loot table and the rarity table
    db.query("SELECT LootTableIndex, RarityTableIndex, percent, minToDrop, maxToDrop FROM LootMatrix WHERE LootMatrixIndex=? ORDER BY rowid;", [&](sqlite3_stmt* s) {
        tables.emplace_back(sqlite3_column_int64(s, 0), sqlite3_column_int64(s, 1));
        out.push_back({sqlite3_column_double(s, 2), sqlite3_column_int(s, 3), sqlite3_column_int(s, 4), {}});
    }, {matrix});
    for (size_t l = 0; l < out.size(); ++l) {
        std::vector<std::pair<double, int>> steps;
        db.query("SELECT randmax, rarity FROM RarityTable WHERE RarityTableIndex=?;",
                 [&](sqlite3_stmt* s) { steps.push_back({sqlite3_column_double(s, 0), sqlite3_column_int(s, 1)}); }, {tables[l].second});
        std::vector<qlonglong> items;
        std::vector<int> rarities;
        db.query("SELECT t.itemid, i.rarity FROM LootTable t LEFT JOIN (SELECT c.id AS lot, x.rarity FROM ComponentsRegistry c"
                 " JOIN ItemComponent x ON x.id=c.component_id WHERE c.component_type=11) i ON i.lot=t.itemid WHERE t.LootTableIndex=? ORDER BY t.rowid;",
                 [&](sqlite3_stmt* s) {
                     items.push_back(sqlite3_column_int64(s, 0));
                     rarities.push_back(sqlite3_column_int(s, 1));
                 }, {tables[l].first});
        const auto draws = draw_chances(rarities, steps);
        std::map<qlonglong, double> together;  // a table can name an item twice
        for (size_t i = 0; i < items.size(); ++i) together[items[i]] += draws[i];
        out[l].per_draw.assign(together.begin(), together.end());
    }
    return out;
}

std::vector<std::pair<qlonglong, double>> contents_of(DbManager& db, qlonglong matrix) {
    std::map<qlonglong, double> none;
    for (const LootLine& l : loot_lines(db, matrix))
        for (const auto& [lot, chance] : l.per_draw) none.try_emplace(lot, 1.0).first->second *= 1 - drop_chance(l.roll, l.min, l.max, std::min(chance, 1.0));
    std::vector<std::pair<qlonglong, double>> out;
    for (const auto& [lot, chance] : none) out.push_back({lot, 1 - chance});
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}

std::vector<ItemSource> item_sources(DbManager& db, qlonglong lot) {
    std::vector<ItemSource> out;
    auto part = [](const std::function<void()>& read) {
        try {
            read();
        } catch (const DbError&) {}  // a version without that table or column
    };

    part([&] {
        const auto matrices = matrices_with(db, lot);
        auto objects = [&](const char* how, const char* table, int component, bool chances) {
            part([&] {
                db.query(std::string("SELECT DISTINCT c.id, x.LootMatrixIndex FROM ComponentsRegistry c JOIN ") + table +
                             " x ON x.id=c.component_id WHERE c.component_type=? AND x.LootMatrixIndex IS NOT NULL;",
                         [&](sqlite3_stmt* s) {
                             const auto m = matrices.find(sqlite3_column_int64(s, 1));
                             if (m != matrices.end())
                                 out.push_back({how, "Objects", sqlite3_column_int64(s, 0), QString("loot matrix %1").arg(m->first), chances ? m->second : -1});
                         }, {component});
            });
        };
        objects("Smashing", "DestructibleComponent", 7, true);
        objects("Inside", "PackageComponent", 53, true);
        objects("Shops", "VendorComponent", 16, false);
        part([&] {
            db.query("SELECT DISTINCT objectTemplate, LootMatrixIndex, activityRating FROM ActivityRewards WHERE LootMatrixIndex IS NOT NULL;", [&](sqlite3_stmt* s) {
                const auto m = matrices.find(sqlite3_column_int64(s, 1));
                if (m == matrices.end()) return;
                const int rating = sqlite3_column_int(s, 2);
                out.push_back({"Activities", "Activities", sqlite3_column_int64(s, 0),
                               QString("loot matrix %1").arg(m->first) + (rating > 0 ? QString(", rating %1").arg(rating) : ""), m->second});
            });
        });
        part([&] {
            db.query("SELECT DISTINCT chainIndex, chainLevel, lootMatrixID FROM SmashableChain;", [&](sqlite3_stmt* s) {
                const auto m = matrices.find(sqlite3_column_int64(s, 2));
                if (m != matrices.end())
                    out.push_back({"Smashing", "", 0, QString("smash chain %1, level %2").arg(sqlite3_column_int(s, 0)).arg(sqlite3_column_int(s, 1))});  // it has its own rarity table
            });
        });
    });

    for (const bool again : {false, true})
        for (int slot = 1; slot <= 4; ++slot)
            part([&] {
                const std::string item = "reward_item" + std::to_string(slot) + (again ? "_repeatable" : ""),
                                  count = "reward_item" + std::to_string(slot) + (again ? "_repeat_count" : "_count");
                std::string choices;
                for (int i = 1; i <= 4; ++i)
                    choices += (i > 1 ? "+" : "") + std::string("(COALESCE(reward_item") + std::to_string(i) + (again ? "_repeatable" : "") + ",0)>0)";
                db.query("SELECT id, " + count + ", isChoiceReward, " + choices + ", repeatable FROM Missions WHERE " + item + "=?;", [&](sqlite3_stmt* s) {
                    if (again && !sqlite3_column_int(s, 4)) return;
                    QStringList detail;
                    if (const int n = sqlite3_column_int(s, 1); n > 1) detail << QString("%1 of them").arg(n);
                    if (const int n = sqlite3_column_int(s, 3); sqlite3_column_int(s, 2) && n > 1) detail << QString("one of %1 to choose from").arg(n);
                    if (again) detail << "when done again";
                    out.push_back({"Missions", "Missions", sqlite3_column_int64(s, 0), detail.join(", ")});
                }, {lot});
            });
    part([&] {
        db.query("SELECT DISTINCT missionID FROM MissionEmail WHERE attachmentLOT=?;",
                 [&](sqlite3_stmt* s) { out.push_back({"Missions", "Missions", sqlite3_column_int64(s, 0), "by mail"}); }, {lot});
    });
    part([&] {
        db.query("SELECT LevelID, count FROM Rewards WHERE RewardType=0 AND value=? ORDER BY LevelID;", [&](sqlite3_stmt* s) {
            const int n = sqlite3_column_int(s, 1);
            out.push_back({"Levels", "", 0, QString("level %1").arg(sqlite3_column_int(s, 0)) + (n > 1 ? QString(", %1 of them").arg(n) : "")});
        }, {lot});
    });
    part([&] {
        db.query("SELECT code FROM RewardCodes WHERE attachmentLOT=?;",
                 [&](sqlite3_stmt* s) { out.push_back({"Codes", "", 0, "code " + db.text(s, 0)}); }, {lot});
    });
    part([&] {
        db.query("SELECT DISTINCT NPCLot FROM TamingBuildPuzzles WHERE PuzzleModelLot=?;",
                 [&](sqlite3_stmt* s) { out.push_back({"Pet taming", "Objects", sqlite3_column_int64(s, 0), "the model of its puzzle"}); }, {lot});
    });
    part([&] {
        static const QRegularExpression other("[^0-9]+");
        db.query("SELECT c.id, i.subItems FROM ItemComponent i JOIN ComponentsRegistry c ON c.component_id=i.id AND c.component_type=11"
                 " WHERE i.subItems LIKE '%' || ? || '%';",
                 [&](sqlite3_stmt* s) {
                     if (db.text(s, 1).split(other, Qt::SkipEmptyParts).contains(QString::number(lot)))
                         out.push_back({"With another item", "Objects", sqlite3_column_int64(s, 0), "worn together with it"});
                 }, {lot});
    });
    part([&] {
        db.query("SELECT DISTINCT proxyLOT FROM ItemProxies WHERE itemLOT=?;",
                 [&](sqlite3_stmt* s) { out.push_back({"With another item", "Objects", sqlite3_column_int64(s, 0), "stands in for it"}); }, {lot});
    });

    static const QStringList order = {"Missions", "Smashing", "Inside", "Shops", "Activities", "Levels", "Pet taming", "Codes", "With another item"};
    std::stable_sort(out.begin(), out.end(), [&](const ItemSource& a, const ItemSource& b) {
        const auto x = order.indexOf(a.how), y = order.indexOf(b.how);
        return x != y ? x < y : a.chance > b.chance;
    });
    return out;
}

} // namespace resource_manager
