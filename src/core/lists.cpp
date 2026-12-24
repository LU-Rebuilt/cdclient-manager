#include "lists.h"
#include "checks.h"
#include "mission_graph.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace cdclient_manager {

#define DESTRUCTIBLE                                                                                         \
    "SELECT o.id AS [LOT@Objects], o.type AS [Type], d.faction AS [Faction], d.factionList AS [All factions]," \
    " d.life AS [Health], d.armor AS [Armor], d.imagination AS [Imagination], d.level AS [Level],"           \
    " d.LootMatrixIndex AS [Loot matrix], d.CurrencyIndex AS [Coins], d.isnpc AS [NPC], d.isSmashable AS [Smashable]," \
    " o.nametag AS [Name tag], c.component_id AS [DestructibleComponent]"                                    \
    " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN DestructibleComponent d ON d.id=c.component_id" \
    " WHERE c.component_type=7"

namespace {
ListRows read_mission_problems(DbManager& db, Names& names) {
    const MissionGraph graph = read_missions(db, names);
    ListRows out;
    out.columns = {{"Mission", "Missions"}, {"Name", ""}, {"What is wrong", ""}, {"Needs", ""}};
    for (const MissionProblem& p : graph.problems) {
        const MissionNode& m = graph.missions.at(p.mission);
        out.rows.push_back({p.mission, m.name, p.text, m.expression});
    }
    return out;
}
} // namespace

// The rows of a component table by object. Joined as one table: component by component, SQLite
// may go through all objects for each row.
#define OF(table, type) "(SELECT c.id AS lot, x.* FROM ComponentsRegistry c JOIN " table " x ON x.id=c.component_id WHERE c.component_type=" type ")"

static const std::vector<ListInfo::Edit> kSmashEdits = {
    {"Health", "DestructibleComponent", "life", "DestructibleComponent"}, {"Armor", "DestructibleComponent", "armor", "DestructibleComponent"},
    {"Imagination", "DestructibleComponent", "imagination", "DestructibleComponent"}, {"Level", "DestructibleComponent", "level", "DestructibleComponent"},
    {"Loot matrix", "DestructibleComponent", "LootMatrixIndex", "DestructibleComponent"}, {"Coins", "DestructibleComponent", "CurrencyIndex", "DestructibleComponent"},
    {"Smashable", "DestructibleComponent", "isSmashable", "DestructibleComponent"}, {"Name tag", "Objects", "nametag", "LOT"}};

const std::vector<ListInfo>& lists() {
    static const std::vector<ListInfo> list = {
        {"Items", "Items", "Every item with its price, slot and rarity (LEGO: SampleItemView)",
         "SELECT o.id AS [LOT@Objects], o.name AS [Internal name], t.description AS [Kind], i.equipLocation AS [Worn on],"
         " i.baseValue AS [Price], i.rarity AS [Rarity], i.stackSize AS [Stack], i.inLootTable AS [In loot], i.inVendor AS [In shops],"
         " i.isUnique AS [Only one], i.isBOP AS [Bound when picked up], i.isBOE AS [Bound when worn], i.isTwoHanded AS [Two hands],"
         " i.isKitPiece AS [Part of a set], i.reqPrecondition AS [Needs], i.id AS [ItemComponent]"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN ItemComponent i ON i.id=c.component_id"
         " LEFT JOIN mapItemTypes t ON t.id=i.itemType WHERE c.component_type=11 ORDER BY o.id", nullptr,
         {{"Price", "ItemComponent", "baseValue", "ItemComponent"}, {"Rarity", "ItemComponent", "rarity", "ItemComponent"}, {"Stack", "ItemComponent", "stackSize", "ItemComponent"},
          {"In loot", "ItemComponent", "inLootTable", "ItemComponent"}, {"In shops", "ItemComponent", "inVendor", "ItemComponent"},
          {"Bound when picked up", "ItemComponent", "isBOP", "ItemComponent"}, {"Bound when worn", "ItemComponent", "isBOE", "ItemComponent"},
          {"Needs", "ItemComponent", "reqPrecondition", "ItemComponent"}, {"Internal name", "Objects", "name", "LOT"}}},
        {"Items", "Bricks", "Bricks with LEGO's part number, price and files (LEGO: BrickView, vwBrickPrice, vBrickRenderAssets, BrickPhysics)",
         "SELECT o.id AS [LOT@Objects], b.LEGOBrickID AS [LEGO part], i.baseValue AS [Price], i.rarity AS [Rarity], i.stackSize AS [Stack],"
         " i.inLootTable AS [In loot], i.inVendor AS [In shops], r.render_asset AS [Model], p.physics_asset AS [Physics]"
         " FROM BrickIDTable b JOIN Objects o ON o.id=b.NDObjectID"
         " LEFT JOIN " OF("ItemComponent", "11") " i ON i.lot=o.id LEFT JOIN " OF("RenderComponent", "2") " r ON r.lot=o.id"
         " LEFT JOIN " OF("PhysicsComponent", "3") " p ON p.lot=o.id"
         " ORDER BY o.id"},
        {"Items", "Reward models", "Models given as rewards, and the .lxfml with their bricks (LEGO: vRewardModelFileNames)",
         "SELECT o.id AS [LOT@Objects], 'BrickModels/' || replace(replace(replace(f, rtrim(f, replace(f,'/','')), ''), '.nif','.lxfml'), '.kfm','.lxfml')"
         " AS [Bricks], asset AS [Model], folder AS [LXFML folder] FROM"
         " (SELECT c.id AS id, replace(r.render_asset,'\\','/') AS f, r.render_asset AS asset, r.LXFMLFolder AS folder"
         "  FROM ComponentsRegistry c JOIN ItemComponent i ON i.id=c.component_id"
         "  JOIN ComponentsRegistry k ON k.id=c.id AND k.component_type=2 JOIN RenderComponent r ON r.id=k.component_id"
         "  WHERE c.component_type=11 AND i.buildTypes & 2 AND r.render_asset<>'') m JOIN Objects o ON o.id=m.id ORDER BY o.id"},

        {"Characters", "All that can be smashed", "Health, factions and loot (LEGO: vwDestructibleComponent)", DESTRUCTIBLE " ORDER BY o.type, o.id", nullptr, kSmashEdits},
        {"Characters", "NPCs", "Of those, the ones marked as NPC (LEGO: vwDestructibleComponentNPCs)", DESTRUCTIBLE " AND d.isnpc=1 ORDER BY o.type, o.id", nullptr, kSmashEdits},
        {"Characters", "NPCs with a name tag", "LEGO: vwDestructibleComponentNPCsTAGS", DESTRUCTIBLE " AND d.isnpc=1 AND o.nametag=1 ORDER BY o.type, o.id", nullptr, kSmashEdits},
        {"Characters", "Vendors", "Who sells, at what price, and how many different items",
         "SELECT o.id AS [LOT@Objects], v.buyScalar AS [Buy price x], v.sellScalar AS [Sell price x], v.refreshTimeSeconds AS [New stock after s],"
         " v.LootMatrixIndex AS [Loot matrix], (SELECT count(DISTINCT t.itemid) FROM LootMatrix m JOIN LootTable t ON"
         " t.LootTableIndex=m.LootTableIndex WHERE m.LootMatrixIndex=v.LootMatrixIndex) AS [Items], v.id AS [VendorComponent]"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN VendorComponent v ON v.id=c.component_id WHERE c.component_type=16 ORDER BY o.id", nullptr,
         {{"Buy price x", "VendorComponent", "buyScalar", "VendorComponent"}, {"Sell price x", "VendorComponent", "sellScalar", "VendorComponent"},
          {"New stock after s", "VendorComponent", "refreshTimeSeconds", "VendorComponent"}}},

        {"Loot", "Items by loot matrix", "What each loot matrix can give. Chance: at least one, each time the matrix is rolled, as DarkflameServer "
         "draws it; the shops use the matrices differently (LEGO: LootItemsByMatrix)",
         "SELECT t.itemid AS [LOT@Objects], m.LootMatrixIndex AS [Loot matrix], m.rowid AS [Matrix row], m.LootTableIndex AS [Loot table], m.RarityTableIndex AS [Rarity table],"
         " i.rarity AS [Rarity], m.percent AS [Roll], m.minToDrop AS [Min], m.maxToDrop AS [Max], t.MissionDrop AS [Missions only]"
         " FROM LootMatrix m JOIN LootTable t ON t.LootTableIndex=m.LootTableIndex"
         " LEFT JOIN " OF("ItemComponent", "11") " i ON i.lot=t.itemid"
         " ORDER BY m.LootMatrixIndex, m.rowid, t.rowid", nullptr, {}, true},

        {"Missions", "Missions", "Who gives them, where they end, and what they reward",
         "SELECT m.id AS [Mission@Missions], m.defined_type AS [Type], m.defined_subtype AS [Subtype], m.isMission AS [Mission, not achievement],"
         " NULLIF(m.offer_objectID,-1) AS [Given by@Objects], NULLIF(m.target_objectID,-1) AS [Ends at@Objects], m.prereqMissionID AS [Needs],"
         " m.reward_currency AS [Coins], m.LegoScore AS [U-Score], NULLIF(m.reward_item1,-1) AS [Item 1@Objects], NULLIF(m.reward_item2,-1) AS [Item 2@Objects],"
         " NULLIF(m.reward_item3,-1) AS [Item 3@Objects], NULLIF(m.reward_item4,-1) AS [Item 4@Objects], m.isChoiceReward AS [Choose one], m.repeatable AS [Repeatable]"
         " FROM Missions m ORDER BY m.id", nullptr,
         {{"Coins", "Missions", "reward_currency", "Mission"}, {"U-Score", "Missions", "LegoScore", "Mission"}, {"Repeatable", "Missions", "repeatable", "Mission"}}},
        {"Missions", "What is wrong with missions", "Missions nobody can start, nobody gives, or that name something that is not there", "", read_mission_problems},

        {"Objects", "Components", "Every component of every object (LEGO: SampleViewComponents, vComponentsRegistryWithTypes)",
         "SELECT o.id AS [LOT@Objects], c.component_type AS [Component@component_type], c.component_id AS [Component ID]"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id ORDER BY o.id, c.component_type"},
        {"Objects", "Models and physics files", "LEGO: vObjectComponentAssets",
         "SELECT o.id AS [LOT@Objects], o.type AS [Type], 'Model' AS [Part], r.render_asset AS [File], r.id AS [Component ID]"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN RenderComponent r ON r.id=c.component_id WHERE c.component_type=2"
         " UNION ALL SELECT o.id, o.type, 'Physics', p.physics_asset, p.id"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN PhysicsComponent p ON p.id=c.component_id WHERE c.component_type=3 ORDER BY 1"},
        {"Objects", "Scripts", "Server and client scripts (LEGO: SampleSCriptComponent)",
         "SELECT o.id AS [LOT@Objects], o.type AS [Type], s.script_name AS [Server script], s.client_script_name AS [Client script], s.id AS [ScriptComponent]"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN ScriptComponent s ON s.id=c.component_id WHERE c.component_type=5 ORDER BY o.id"},
        {"Objects", "Can move, without a script", "LEGO: MovableObjectsThatDontHaveScript",
         "SELECT o.id AS [LOT@Objects], o.type AS [Type], p.speed AS [Speed], p.physics_asset AS [Physics]"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN PhysicsComponent p ON p.id=c.component_id WHERE c.component_type=1"
         " AND o.id NOT IN (SELECT id FROM ComponentsRegistry WHERE component_type=5 AND id IS NOT NULL) ORDER BY o.id"},
        {"Objects", "Looks", "Model, icon, shader and effects (LEGO: SampleRenderView)",
         "SELECT o.id AS [LOT@Objects], o.type AS [Type], r.render_asset AS [Model], r.icon_asset AS [Icon file], r.shader_id AS [Shader@mapShaders],"
         " r.effect1 AS [Effect 1], r.effect2 AS [Effect 2], r.effect3 AS [Effect 3], r.effect4 AS [Effect 4], r.effect5 AS [Effect 5], r.effect6 AS [Effect 6],"
         " r.animationGroupIDs AS [Animation groups], r.fade AS [Fades], r.usedropshadow AS [Drop shadow], r.id AS [RenderComponent]"
         " FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN RenderComponent r ON r.id=c.component_id WHERE c.component_type=2 ORDER BY o.id", nullptr,
         {{"Model", "RenderComponent", "render_asset", "RenderComponent"}, {"Icon file", "RenderComponent", "icon_asset", "RenderComponent"}, {"Shader", "RenderComponent", "shader_id", "RenderComponent"}}},
        {"Objects", "Physics", "Speeds, sizes and collision (LEGO: SamplePhysicsView)",
         "SELECT o.id AS [LOT@Objects], c.component_type AS [Component@component_type], p.physics_asset AS [Physics], p.speed AS [Speed], p.rotSpeed AS [Turn speed],"
         " p.jump AS [Jump], p.doublejump AS [Double jump], p.airSpeed AS [Air speed], p.jumpAirSpeed AS [Jump air speed], p.playerHeight AS [Height],"
         " p.playerRadius AS [Radius], p.pcShapeType AS [Shape], p.collisionGroup AS [Collision group], p.static AS [Static], p.boundaryAsset AS [Boundary],"
         " p.id AS [PhysicsComponent] FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN PhysicsComponent p ON p.id=c.component_id"
         " WHERE c.component_type IN (1,3) ORDER BY o.id"},

        {"What is missing", "Files of objects", "Models, icons, physics and client scripts that are not among the client's files", "", find_missing_files},
        {"What is missing", "Icons", "Icons that something uses and whose picture is not among the client's files", "", find_missing_icons},
        {"What is missing", "Translations", "Game text that some languages have and others do not", "", find_missing_texts},
        {"What is missing", "Names", "Objects, missions and skills that should have a name in the game text (localize is 1) and have none", "", find_nameless},
        {"What is missing", "Goods in shops", "Vendors that have nothing to sell", "", find_empty_shops},
        {"What is missing", "Ways to get an item", "Items that nothing in the database gives. A script still can, and many are parts, tests or for game masters", "", find_unobtainable},
    };
    return list;
}

namespace {

std::map<qlonglong, QString> names_of(Names& names, const std::string& table) {
    std::map<qlonglong, QString> out;
    if (table == "component_type") {
        for (const ComponentType& c : component_types()) out[c.type] = c.name;
        return out;
    }
    for (const Relation& r : relations())
        if (table == r.parent) return names.all(table, r.parent_column);
    return out;
}

void add_chances(DbManager& db, ListRows& list) {
    auto at = [&](const char* title) {
        for (size_t i = 0; i < list.columns.size(); ++i)
            if (list.columns[i].title == title) return i;
        throw DbError(std::string("no column ") + title);
    };
    const size_t line = at("Matrix row"), table = at("Loot table"), rarities = at("Rarity table"), rarity = at("Rarity"),
                 roll = at("Roll"), min = at("Min"), max = at("Max");
    std::map<qlonglong, std::vector<std::pair<double, int>>> steps;
    db.query("SELECT RarityTableIndex, randmax, rarity FROM RarityTable;", [&](sqlite3_stmt* s) {
        steps[sqlite3_column_int64(s, 0)].push_back({sqlite3_column_double(s, 1), sqlite3_column_int(s, 2)});
    });
    list.columns.push_back({"Chance %", ""});
    std::map<std::pair<qlonglong, qlonglong>, std::vector<double>> drawn;  // by loot table and rarity table
    for (size_t from = 0, to; from < list.rows.size(); from = to) {
        const auto& first = list.rows[from];
        auto same = [&](size_t i) { return list.rows[i][line] == first[line]; };  // the items of one line of the matrix
        for (to = from; to < list.rows.size() && same(to);) ++to;
        auto [known, added] = drawn.try_emplace({first[table].toLongLong(), first[rarities].toLongLong()});
        if (added || known->second.size() != to - from) {
            std::vector<int> items;
            for (size_t i = from; i < to; ++i) items.push_back(list.rows[i][rarity].toInt());
            known->second = draw_chances(items, steps[first[rarities].toLongLong()]);
        }
        const double r = first[roll].toDouble();
        const int lowest = first[min].toInt(), highest = first[max].toInt();
        for (size_t i = from; i < to; ++i)
            list.rows[i].push_back(std::round(drop_chance(r, lowest, highest, known->second[i - from]) * 1e6) / 1e4);
    }
}

} // namespace

std::vector<double> draw_chances(const std::vector<int>& item_rarities, std::vector<std::pair<double, int>> steps) {
    std::vector<double> out(item_rarities.size());
    // The server goes through the items from the rarest on.
    std::vector<size_t> order(item_rarities.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return item_rarities[a] > item_rarities[b]; });
    std::sort(steps.begin(), steps.end());
    auto draw = [&](int rarity, double chance) {
        std::vector<size_t> possible;
        bool found = false;
        for (size_t i : order) {
            if (item_rarities[i] == rarity) {
                possible.push_back(i);
                found = true;
            } else if (item_rarities[i] < rarity && !found) {
                possible.push_back(i);
                rarity = item_rarities[i];
            }
        }
        for (size_t i : possible) out[i] += chance / static_cast<double>(possible.size());
    };
    double below = 0;
    for (const auto& [up_to, rarity] : steps) {
        const double end = std::clamp(up_to, below, 1.0);
        if (end > below) draw(rarity, end - below);
        below = end;
    }
    if (below < 1) draw(1, 1 - below);  // no step reaches it
    return out;
}

double drop_chance(double roll, int min, int max, double per_draw) {
    if (max < min) std::swap(min, max);
    min = std::max(min, 0);
    if (max < min) return 0;
    double none = 0;
    for (int n = min; n <= max; ++n) none += std::pow(1 - per_draw, n);
    return std::clamp(roll, 0.0, 1.0) * (1 - none / (max - min + 1));
}

ListRows read_list(DbManager& db, Names& names, const ListInfo& list) {
    if (list.read) return list.read(db, names);
    ListRows out;
    std::vector<std::map<qlonglong, QString>> known;
    db.query(list.sql, [&](sqlite3_stmt* s) {
        const int n = sqlite3_column_count(s);
        if (known.empty())
            for (int c = 0; c < n; ++c) {
                const QString title = QString::fromUtf8(sqlite3_column_name(s, c));
                const std::string refers = title.section('@', 1).toStdString();
                out.columns.push_back({title.section('@', 0, 0), refers});
                known.push_back(refers.empty() ? std::map<qlonglong, QString>() : names_of(names, refers));
                if (!refers.empty()) out.columns.push_back({c == 0 ? "Name" : title.section('@', 0, 0) + " name", ""});
            }
        auto& row = out.rows.emplace_back();
        row.reserve(out.columns.size() + 1);
        for (int c = 0; c < n; ++c) {
            const QVariant v = db.value(s, c);
            row.push_back(v);
            if (sqlite3_column_name(s, c) && std::strchr(sqlite3_column_name(s, c), '@')) {
                const auto name = v.isValid() ? known[static_cast<size_t>(c)].find(v.toLongLong()) : known[static_cast<size_t>(c)].end();
                row.push_back(name == known[static_cast<size_t>(c)].end() ? QVariant() : QVariant(name->second));
            }
        }
    });
    if (list.chances && !out.rows.empty()) add_chances(db, out);
    return out;
}

} // namespace cdclient_manager
