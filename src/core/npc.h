#pragma once
// npc.h — makes a whole minifig NPC in one step: the object, its looks, clothes, collision,
// health, skills, shop, missions and script. The order is that of LEGO's own NPC tool (the
// NPCCreate_ procedures of its database); values not asked for are the usual ones of the 152
// minifigs that give missions in 1.10.64.

#include "editor.h"

namespace cdclient_manager {

struct NpcPlan {
    QString name;          // what players see
    QString internal_name; // empty: the same
    QString description;
    QString type = "NPC";
    bool name_tag = true;

    // MinifigComponent. Colors are BrickColors.id, the rest numbers of the decals.
    int chest = 0, legs = 0, hairstyle = 0, haircolor = 0, chestdecal = 0, eyebrows = 1, eyes = 1, mouth = 1;
    std::vector<qlonglong> wears;  // items

    int health = 1;
    double armor = 0;
    int faction = -1;  // -1: nobody's enemy
    bool smashable = false;
    std::vector<qlonglong> skills;

    struct Shop { qlonglong loot_matrix; double buy = 1, sell = 0.1; int refresh_seconds = 1800; };
    std::optional<Shop> shop;
    struct Mission { qlonglong id; bool offers = true, accepts = true; };
    std::vector<Mission> missions;
    QString server_script, client_script;
};

// The looks and clothes of an object that is there, for another one like it.
// False if it is not a minifig.
bool copy_looks(DbManager& db, qlonglong object, NpcPlan& plan);

// Returns the new object's number, the lowest above all others. Throws DbError.
qlonglong create_npc(Batch& batch, const NpcPlan& plan);

} // namespace cdclient_manager
