#include "npc.h"

#include <algorithm>

namespace cdclient_manager {

namespace {

// Without the columns this database lacks: other versions have others.
int64_t insert(Batch& b, const std::string& table, const RowValues& values) {
    const auto columns = b.db.column_names(table);
    RowValues known;
    for (const auto& v : values)
        if (std::find(columns.begin(), columns.end(), v.first) != columns.end()) known.push_back(v);
    return b.insert(table, known);
}

qlonglong free_id(DbManager& db, const char* table) {
    return std::max<qlonglong>(db.first(std::string("SELECT MAX(id) FROM ") + DbManager::quoted(table) + ";").toLongLong(), 0) + 1;
}

} // namespace

bool copy_looks(DbManager& db, qlonglong object, NpcPlan& plan) {
    bool found = false;
    db.query("SELECT m.chest, m.legs, m.hairstyle, m.haircolor, m.chestdecal, m.eyebrowstyle, m.eyesstyle, m.mouthstyle FROM MinifigComponent m"
             " JOIN ComponentsRegistry c ON c.component_id=m.id AND c.component_type=35 WHERE c.id=? LIMIT 1;",
             [&](sqlite3_stmt* s) {
                 int c = 0;
                 for (int* to : {&plan.chest, &plan.legs, &plan.hairstyle, &plan.haircolor, &plan.chestdecal, &plan.eyebrows, &plan.eyes, &plan.mouth})
                     *to = sqlite3_column_int(s, c++);
                 found = true;
             }, {object});
    if (!found) return false;
    plan.wears.clear();
    db.query("SELECT i.itemid FROM InventoryComponent i JOIN ComponentsRegistry c ON c.component_id=i.id AND c.component_type=17"
             " WHERE c.id=? AND i.equip<>0 ORDER BY i.rowid;",
             [&](sqlite3_stmt* s) { plan.wears.push_back(sqlite3_column_int64(s, 0)); }, {object});
    return true;
}

qlonglong create_npc(Batch& b, const NpcPlan& plan) {
    if (plan.name.trimmed().isEmpty()) throw DbError("The NPC needs a name");
    DbManager& db = b.db;
    const qlonglong lot = free_id(db, "Objects");
    const QVariant none;
    const bool texts = b.locale && !b.locale->languages().isEmpty();

    insert(b, "Objects", {{"id", lot}, {"name", plan.internal_name.isEmpty() ? plan.name : plan.internal_name}, {"placeable", 1}, {"type", plan.type},
                          {"description", plan.description.isEmpty() ? none : QVariant(plan.description)}, {"localize", texts ? 1 : 0},
                          {"displayName", plan.name}, {"nametag", plan.name_tag ? 1 : 0}, {"locStatus", texts ? 2 : 0}, {"HQ_valid", 0}});
    if (texts)
        for (const QString& language : b.locale->languages()) b.set_text(QString("Objects_%1_name").arg(lot), language, plan.name);

    auto component = [&](int type, qlonglong id) {
        insert(b, "ComponentsRegistry", {{"id", lot}, {"component_type", type}, {"component_id", id}});
    };

    // The game's NPCs use one of these by what they do.
    const QString model = plan.shop ? "animations\\\\minifig\\\\mf_vendor.kfm" : !plan.missions.empty() ? "animations\\\\minifig\\\\mf_mission-givers.kfm"
                                                                                                        : "animations\\\\minifig\\\\mf_ambient.kfm";
    const qlonglong render = free_id(db, "RenderComponent");
    // The animations that most of those with this model have
    const QVariant animations = db.first("SELECT animationGroupIDs FROM RenderComponent WHERE render_asset=? AND animationGroupIDs<>''"
                                         " GROUP BY animationGroupIDs ORDER BY COUNT(*) DESC, animationGroupIDs LIMIT 1;", {model});
    insert(b, "RenderComponent", {{"id", render}, {"render_asset", model}, {"shader_id", 14}, {"effect1", 93}, {"animationGroupIDs", animations}, {"fade", 1},
                                  {"usedropshadow", 0}, {"preloadAnimations", 0}, {"fadeInTime", 1.0}, {"maxShadowDistance", 0.0}, {"ignoreCameraCollision", 0},
                                  {"gradualSnap", 0}, {"AudioMetaEventSet", "Emotes_Non_Player"}, {"staticBillboard", 0}, {"attachIndicatorsToNode", 0}});
    component(2, render);

    const qlonglong physics = free_id(db, "PhysicsComponent");
    insert(b, "PhysicsComponent", {{"id", physics}, {"static", 1.0}, {"jump", 0.0}, {"doublejump", 0.0}, {"speed", 5.0}, {"rotSpeed", 360.0}, {"playerHeight", 4.4},
                                   {"playerRadius", 1.0}, {"pcShapeType", 2}, {"collisionGroup", 3}, {"airSpeed", 5.0}, {"jumpAirSpeed", 25.0}});
    component(3, physics);

    const qlonglong health = free_id(db, "DestructibleComponent");
    insert(b, "DestructibleComponent", {{"id", health}, {"faction", plan.faction}, {"factionList", QString::number(plan.faction)}, {"life", plan.health},
                                        {"imagination", 0}, {"level", 0}, {"armor", plan.armor}, {"death_behavior", 0}, {"isnpc", 1}, {"attack_priority", 1},
                                        {"isSmashable", plan.smashable ? 1 : 0}});
    component(7, health);

    if (!plan.server_script.isEmpty() || !plan.client_script.isEmpty()) {
        const qlonglong script = free_id(db, "ScriptComponent");
        insert(b, "ScriptComponent", {{"id", script}, {"script_name", plan.server_script.isEmpty() ? none : QVariant(plan.server_script)},
                                      {"client_script_name", plan.client_script.isEmpty() ? none : QVariant(plan.client_script)}});
        component(5, script);
    }
    if (!plan.skills.empty()) {
        component(9, 0);
        for (qlonglong skill : plan.skills)
            insert(b, "ObjectSkills", {{"objectTemplate", lot}, {"skillID", skill}});
    }

    const qlonglong minifig = free_id(db, "MinifigComponent");
    insert(b, "MinifigComponent", {{"id", minifig}, {"head", 0}, {"chest", plan.chest}, {"legs", plan.legs}, {"hairstyle", plan.hairstyle},
                                   {"haircolor", plan.haircolor}, {"chestdecal", plan.chestdecal}, {"headcolor", 0}, {"lefthand", 0}, {"righthand", 0},
                                   {"eyebrowstyle", plan.eyebrows}, {"eyesstyle", plan.eyes}, {"mouthstyle", plan.mouth}});
    component(35, minifig);
    if (!plan.wears.empty()) {
        const qlonglong inventory = free_id(db, "InventoryComponent");
        for (qlonglong item : plan.wears) insert(b, "InventoryComponent", {{"id", inventory}, {"itemid", item}, {"count", 1}, {"equip", 1}});
        component(17, inventory);
    }

    if (plan.shop) {
        const qlonglong shop = free_id(db, "VendorComponent");
        insert(b, "VendorComponent", {{"id", shop}, {"buyScalar", plan.shop->buy}, {"sellScalar", plan.shop->sell},
                                      {"refreshTimeSeconds", static_cast<double>(plan.shop->refresh_seconds)}, {"LootMatrixIndex", plan.shop->loot_matrix}});
        component(16, shop);
    }
    if (!plan.missions.empty()) {
        const qlonglong offers = free_id(db, "MissionNPCComponent");
        for (const auto& m : plan.missions) {
            insert(b, "MissionNPCComponent", {{"id", offers}, {"missionID", m.id}, {"offersMission", m.offers ? 1 : 0}, {"acceptsMission", m.accepts ? 1 : 0}});
            // The mission names its giver too. One that has none gets this one.
            const QVariant row = db.first("SELECT rowid FROM Missions WHERE id=? LIMIT 1;", {m.id});
            if (!row.isValid()) throw DbError("There is no mission " + std::to_string(m.id));
            for (const auto& [does, column] : {std::pair(m.offers, "offer_objectID"), std::pair(m.accepts, "target_objectID")})
                if (does && db.first(std::string("SELECT ") + column + " FROM Missions WHERE rowid=?;", {row}).toLongLong() <= 0)
                    b.set("Missions", row.toLongLong(), column, lot);
        }
        component(73, offers);
    }
    return lot;
}

} // namespace cdclient_manager
