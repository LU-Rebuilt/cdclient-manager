#pragma once
// npc.h — makes a whole minifig NPC in one step: the object, its looks, clothes, collision,
// health, skills, shop, missions and script. The order is that of LEGO's own NPC tool (the
// NPCCreate_ procedures of its database); values not asked for are the usual ones of the 148
// minifigs that give missions in 1.10.64.

#include "editor.h"
#include "minifig.h"

namespace resource_manager {

struct NpcPlan : MinifigLook {
    QString name;          // what players see
    QString internal_name; // empty: the same
    QString description;
    QString type = "NPC";
    bool name_tag = true;

    int health = 1;
    double armor = 0;
    int faction = -1;  // -1: nobody's enemy
    bool smashable = false;
    std::vector<qlonglong> skills;

    struct Shop { qlonglong loot_matrix = 0; double buy = 1, sell = 0.1; int refresh_seconds = 1800; };  // 0: a new, empty list of goods
    std::optional<Shop> shop;
    struct Mission { qlonglong id; bool offers = true, accepts = true; };
    std::vector<Mission> missions;
    QString server_script, client_script;
};

// Returns the new object's number: free_number(). Throws DbError.
qlonglong create_npc(Batch& batch, const NpcPlan& plan);

} // namespace resource_manager
