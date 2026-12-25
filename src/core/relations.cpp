#include "relations.h"

namespace resource_manager {

const std::vector<Relation>& relations() {
    static const std::vector<Relation> list = {
        {"Activities", "optionalCostLOT", "Objects", "id"},
        {"BrickIDTable", "NDObjectID", "Objects", "id"},
        {"CelebrationParameters", "cameraPathLOT", "Objects", "id"},
        {"ComponentsRegistry", "id", "Objects", "id"},
        {"CurrencyDenominations", "objectid", "Objects", "id"},
        {"InventoryComponent", "itemid", "Objects", "id"},
        {"ItemComponent", "currencyLOT", "Objects", "id"},
        {"ItemComponent", "commendationLOT", "Objects", "id"},
        {"LUPExhibitModelData", "LOT", "Objects", "id"},
        {"LootTable", "itemid", "Objects", "id"},
        {"MissionEmail", "attachmentLOT", "Objects", "id"},
        {"Missions", "offer_objectID", "Objects", "id"},
        {"Missions", "target_objectID", "Objects", "id"},
        {"Missions", "reward_item1", "Objects", "id"},
        {"Missions", "reward_item2", "Objects", "id"},
        {"Missions", "reward_item3", "Objects", "id"},
        {"Missions", "reward_item4", "Objects", "id"},
        {"Missions", "reward_item1_repeatable", "Objects", "id"},
        {"Missions", "reward_item2_repeatable", "Objects", "id"},
        {"Missions", "reward_item3_repeatable", "Objects", "id"},
        {"Missions", "reward_item4_repeatable", "Objects", "id"},
        {"ModularBuildComponent", "createdLOT", "Objects", "id"},
        {"NpcIcons", "LOT", "Objects", "id"},
        {"NpcIcons", "compositeLOTMultiMission", "Objects", "id"},
        {"NpcIcons", "compositeLOTMultiMissionVentor", "Objects", "id"},
        {"ObjectSkills", "objectTemplate", "Objects", "id"},
        {"RebuildSections", "objectID", "Objects", "id"},
        {"RewardCodes", "attachmentLOT", "Objects", "id"},
        {"TamingBuildPuzzles", "PuzzleModelLot", "Objects", "id"},
        {"TamingBuildPuzzles", "NPCLot", "Objects", "id"},
        {"WhatsCoolItemSpotlight", "itemID", "Objects", "id"},
        {"mapIcon", "LOT", "Objects", "id"},
        {"CelebrationParameters", "iconID", "Icons", "IconID"},
        {"ItemSets", "kitImage", "Icons", "IconID"},
        {"MissionTasks", "IconID", "Icons", "IconID"},
        {"MissionTasks", "largeTaskIconID", "Icons", "IconID"},
        {"MissionText", "IconID", "Icons", "IconID"},
        {"MissionText", "turnInIconID", "Icons", "IconID"},
        {"Missions", "missionIconID", "Icons", "IconID"},
        {"Preconditions", "iconID", "Icons", "IconID"},
        {"RenderComponent", "IconID", "Icons", "IconID"},
        {"SkillBehavior", "skillIcon", "Icons", "IconID"},
        {"WhatsCoolNewsAndTips", "iconID", "Icons", "IconID"},
        {"mapIcon", "iconID", "NpcIcons", "id"},
        {"MissionEmail", "missionID", "Missions", "id"},
        {"MissionNPCComponent", "missionID", "Missions", "id"},
        {"MissionTasks", "id", "Missions", "id"},
        {"MissionText", "id", "Missions", "id"},
        {"CollectibleComponent", "requirement_mission", "Missions", "id"},
        {"ItemSetSkills", "SkillID", "SkillBehavior", "skillID"},
        {"ObjectSkills", "skillID", "SkillBehavior", "skillID"},
        {"BehaviorParameter", "behaviorID", "BehaviorTemplate", "behaviorID"},
        {"SkillBehavior", "behaviorID", "BehaviorTemplate", "behaviorID"},
        {"BehaviorTemplate", "templateID", "BehaviorTemplateName", "templateID"},
        {"BaseCombatAIComponent", "tetherEffectID", "BehaviorEffect", "effectID"},
        {"BehaviorTemplate", "effectID", "BehaviorEffect", "effectID"},
        {"BuffParameters", "EffectID", "BehaviorEffect", "effectID"},
        {"ModuleComponent", "assembledEffectID", "BehaviorEffect", "effectID"},
        {"SkillBehavior", "oomBehaviorEffectID", "BehaviorEffect", "effectID"},
        {"RenderComponent", "effect1", "BehaviorEffect", "effectID"},
        {"RenderComponent", "effect2", "BehaviorEffect", "effectID"},
        {"RenderComponent", "effect3", "BehaviorEffect", "effectID"},
        {"RenderComponent", "effect4", "BehaviorEffect", "effectID"},
        {"RenderComponent", "effect5", "BehaviorEffect", "effectID"},
        {"RenderComponent", "effect6", "BehaviorEffect", "effectID"},
        {"ActivityRewards", "LootMatrixIndex", "LootMatrixIndex", "LootMatrixIndex"},
        {"DestructibleComponent", "LootMatrixIndex", "LootMatrixIndex", "LootMatrixIndex"},
        {"LootMatrix", "LootMatrixIndex", "LootMatrixIndex", "LootMatrixIndex"},
        {"PackageComponent", "LootMatrixIndex", "LootMatrixIndex", "LootMatrixIndex"},
        {"VendorComponent", "LootMatrixIndex", "LootMatrixIndex", "LootMatrixIndex"},
        {"SmashableComponent", "LootMatrixIndex", "LootMatrixIndex", "LootMatrixIndex"},
        {"SmashableChain", "lootMatrixID", "LootMatrixIndex", "LootMatrixIndex"},
        {"LootMatrix", "LootTableIndex", "LootTableIndex", "LootTableIndex"},
        {"LootTable", "LootTableIndex", "LootTableIndex", "LootTableIndex"},
        {"LootMatrix", "RarityTableIndex", "RarityTableIndex", "RarityTableIndex"},
        {"RarityTable", "RarityTableIndex", "RarityTableIndex", "RarityTableIndex"},
        {"SmashableChain", "rarityTableIndex", "RarityTableIndex", "RarityTableIndex"},
        {"DestructibleComponent", "CurrencyIndex", "CurrencyTable", "currencyIndex"},
        {"ActivityRewards", "CurrencyIndex", "CurrencyTable", "currencyIndex"},
        {"SmashableChain", "currencyIndex", "CurrencyTable", "currencyIndex"},
        {"ActivityRewards", "objectTemplate", "Activities", "ActivityID"},
        {"ActivityText", "activityID", "Activities", "ActivityID"},
        {"RebuildComponent", "activityID", "Activities", "ActivityID"},
        {"Animations", "animationGroupID", "AnimationIndex", "animationGroupID"},
        {"Activities", "instanceMapID", "ZoneTable", "zoneID"},
        {"LUPZoneIDs", "zoneID", "ZoneTable", "zoneID"},
        {"PropertyEntranceComponent", "mapID", "ZoneTable", "zoneID"},
        {"PropertyTemplate", "mapID", "ZoneTable", "zoneID"},
        {"PropertyTemplate", "vendorMapID", "ZoneTable", "zoneID"},
        {"ZoneSummary", "zoneID", "ZoneTable", "zoneID"},
        {"ZoneLoadingTips", "zoneid", "ZoneTable", "zoneID"},
        {"RocketLaunchpadControlComponent", "targetZone", "ZoneTable", "zoneID"},
        {"RocketLaunchpadControlComponent", "defaultZoneID", "ZoneTable", "zoneID"},
        {"BuffParameters", "BuffID", "BuffDefinitions", "ID"},
        {"Missions", "reward_emote", "Emotes", "id"},
        {"SpeedchatMenu", "emoteId", "Emotes", "id"},
        {"RebuildSections", "rebuildID", "RebuildComponent", "id"},
        {"RenderComponent", "shader_id", "mapShaders", "id"},
        {"BehaviorEffect", "motionID", "MotionFX", "id"},
        {"BehaviorEffect", "trailID", "TrailEffects", "trailID"},
        {"BaseCombatAIComponent", "combatRole", "AICombatRoles", "id"},
        {"ItemComponent", "offsetGroupID", "AccessoryDefaultLoc", "GroupID"},
        {"PossessableComponent", "controlSchemeID", "ControlSchemes", "control_scheme"},
        {"DestructibleComponent", "faction", "Factions", "faction"},
    };
    return list;
}

const Relation* relation_of(const std::string& table, const std::string& column) {
    for (const Relation& r : relations())
        if (table == r.table && column == r.column) return &r;
    return nullptr;
}

const std::vector<ComponentType>& component_types() {
    static const std::vector<ComponentType> list = {
        {1, "ControllablePhysics", "PhysicsComponent", "id"},
        {2, "Render", "RenderComponent", "id"},
        {3, "SimplePhysics", "PhysicsComponent", "id"},
        {4, "Character", "", ""},
        {5, "Script", "ScriptComponent", "id"},
        {6, "Bouncer", "", ""},
        {7, "Destroyable", "DestructibleComponent", "id"},
        {9, "Skill", "", ""},
        {10, "Spawner", "", ""},
        {11, "Item", "ItemComponent", "id"},
        {12, "Rebuild", "ModularBuildComponent", "id"},
        {13, "RebuildStart", "", ""},
        {14, "RebuildActivator", "", ""},
        {16, "Vendor", "VendorComponent", "id"},
        {17, "Inventory", "InventoryComponent", "id"},
        {18, "ProjectilePhysics", "PhysicsComponent", "id"},
        {19, "ShootingGallery", "Activities", "ActivityID"},
        {20, "RigidBodyPhantomPhysics", "PhysicsComponent", "id"},
        {22, "Chest", "", ""},
        {23, "Collectible", "CollectibleComponent", "id"},
        {24, "Blueprint", "", ""},
        {25, "MovingPlatform", "MovingPlatforms", "id"},
        {26, "Pet", "PetComponent", "id"},
        {27, "PlatformBoundary", "", ""},
        {28, "Module", "ModuleComponent", "id"},
        {29, "Arcade", "JetPackPadComponent", "id"},
        {30, "HavokVehiclePhysics", "VehiclePhysics", "id"},
        {31, "MovementAI", "MovementAIComponent", "id"},
        {32, "Exhibit", "ExhibitComponent", "id"},
        {35, "Minifig", "MinifigComponent", "id"},
        {36, "Property", "", ""},
        {37, "PetNest", "PetNestComponent", "id"},
        {38, "ModelBuilder", "", ""},
        {39, "ScriptedActivity", "Activities", "ActivityID"},
        {40, "PhantomPhysics", "PhysicsComponent", "id"},
        {41, "Springpad", "", ""},
        {42, "Model", "", ""},
        {43, "PropertyEntrance", "PropertyEntranceComponent", "id"},
        {45, "PropertyManagement", "", ""},
        {46, "VehiclePhysics", "VehiclePhysics", "id"},
        {47, "PhysicsSystem", "PhysicsComponent", "id"},
        {48, "QuickBuild", "RebuildComponent", "id"},
        {49, "Switch", "", ""},
        {50, "MiniGameControl", "", ""},
        {51, "Changling", "", ""},
        {52, "ChoiceBuild", "ChoiceBuildComponent", "id"},
        {53, "Package", "PackageComponent", "id"},
        {54, "SoundRepeater", "", ""},
        {55, "SoundAmbient2D", "", ""},
        {56, "SoundAmbient3D", "", ""},
        {59, "CustomBuildAssembly", "", ""},
        {60, "BaseCombatAI", "BaseCombatAIComponent", "id"},
        {61, "ModuleAssembly", "", ""},
        {62, "ShowcaseModelHandler", "", ""},
        {63, "RacingModule", "RacingModuleComponent", "id"},
        {64, "GenericActivator", "", ""},
        {65, "PropertyVendor", "", ""},
        {66, "HFLightDirectionGadget", "", ""},
        {67, "RocketLaunch", "RocketLaunchpadControlComponent", "id"},
        {68, "RocketLanding", "", ""},
        {71, "RacingControl", "Activities", "ActivityID"},
        {72, "FactionTrigger", "", ""},
        {73, "MissionOffer", "MissionNPCComponent", "id"},
        {75, "LupExhibit", "LUPExhibitComponent", "id"},
        {76, "BBB", "", ""},
        {77, "SoundTrigger", "", ""},
        {78, "ProximityMonitor", "ProximityMonitorComponent", "id"},
        {79, "RacingSoundTrigger", "", ""},
        {97, "MultiZoneEntrance", "", ""},
        {100, "DonationVendor", "", ""},
        {102, "AchievementVendor", "", ""},
        {103, "GateRushControl", "Activities", "ActivityID"},
        {104, "RailActivator", "RailActivatorComponent", "id"},
        {105, "Roller", "", ""},
        {106, "PlayerForcedMovement", "", ""},
        {107, "Crafting", "", ""},
        {108, "Possessable", "PossessableComponent", "id"},
        {110, "Possessor", "", ""},
        {111, "MountControl", "", ""},
        {113, "PropertyPlaque", "", ""},
        {114, "BuildBorder", "", ""},
        {116, "CullingPlane", "", ""},
    };
    return list;
}

const ComponentType* component_type(int type) {
    for (const ComponentType& c : component_types())
        if (c.type == type) return &c;
    return nullptr;
}

const char* faction_name(int faction) {
    static const std::map<int, const char*> names = {
        {-1, "none"}, {0, "Generic enemy"}, {1, "Player"}, {2, "Interactives"}, {3, "Friendly NPC"}, {4, "Enemy of players"}, {5, "Flowers"},
        {6, "Smashable"}, {7, "Only the soap spray hits it"}, {8, "Nexus Tower imagination mission"}, {11, "Trap"}, {12, "Gnarled Forest infected chest"},
        {13, "Dragon Hammer smashables"}, {14, "Ninjago staff smashables"}, {16, "Smashable for NPCs only"}, {20, "Activity 1"}, {21, "Activity 2"},
        {22, "Activity 3"}, {23, "Activity 4"}, {24, "Trampoline"}, {25, "Collectible"}, {26, "Power-up"}, {27, "Vignette A"}, {28, "Vignette B"},
        {29, "Pet dig treasure"}, {31, "Vignette"}, {36, "Spider rocket guy"}, {37, "Wall for the spider"}, {38, "Spider boss, invulnerable"},
        {55, "Guards"}, {88, "Smashable by scripts"}, {99, "Player's pets"}, {100, "PvP team 1"}, {101, "PvP team 2"}, {106, "Turrets against smashables"},
        {107, "Spider against the turret"}, {108, "Spider cave moving platform"}, {109, "Spider against the platform"}, {110, "Spider, vulnerable"},
        {111, "Turret"}, {112, "Turret attacker"}, {113, "Cars"}, {114, "Wild skunk pet"}, {115, "Siren"}, {500, "Ninjago pads"},
        {665, "Smashes itself"}, {777, "Turret of players"}, {888, "Explosion test"}, {99998, "Unit test"}, {99999, "Unit test"},
    };
    const auto it = names.find(faction);
    return it == names.end() ? "" : it->second;
}

namespace {
struct Source { const char *table, *key, *name, *phrase; };  // name: an SQL expression
const Source* source(const std::string& table) {
    static const Source sources[] = {
        {"Objects", "id", "COALESCE(NULLIF(displayName,''), name)", "Objects_%1_name"},
        {"Missions", "id", "defined_type || ' / ' || COALESCE(defined_subtype,'')", "Missions_%1_name"},
        {"SkillBehavior", "skillID", "", "SkillBehavior_%1_name"},
        {"ZoneTable", "zoneID", "COALESCE(NULLIF(DisplayDescription,''), zoneName)", "ZoneTable_%1_DisplayDescription"},
        {"Activities", "ActivityID", "(SELECT description FROM ActivityRewards WHERE objectTemplate=ActivityID AND description<>'' LIMIT 1)", "Activities_%1_ActivityName"},
        {"ItemSets", "setID", "", "ItemSets_%1_kitName"},
        {"Icons", "IconID", "COALESCE(NULLIF(IconName,''), IconPath)", ""},
        {"BehaviorEffect", "effectID", "COALESCE(NULLIF(effectName,''), effectType)", ""},
        {"BehaviorTemplateName", "templateID", "name", ""},
        {"BehaviorTemplate", "behaviorID", "(SELECT n.name FROM BehaviorTemplateName n WHERE n.templateID=BehaviorTemplate.templateID)", ""},
        {"AnimationIndex", "animationGroupID", "description", ""},
        {"Emotes", "id", "animationName", ""},
        {"mapShaders", "id", "label", ""},
        {"ControlSchemes", "control_scheme", "scheme_name", ""},
        {"Preconditions", "id", "", "Preconditions_%1_FailureReason"},
        {"PropertyTemplate", "id", "spawnName", "PropertyTemplate_%1_name"},
        {"BuffDefinitions", "ID", "(SELECT group_concat(ParameterName, ', ') FROM BuffParameters WHERE BuffID=BuffDefinitions.ID)", ""},
        {"NpcIcons", "id", "Texture", ""},
        {"RenderComponent", "id", "render_asset", ""},
        {"PhysicsComponent", "id", "physics_asset", ""},
        {"ScriptComponent", "id", "COALESCE(NULLIF(script_name,''), client_script_name)", ""},
    };
    for (const Source& s : sources)
        if (table == s.table) return &s;
    return nullptr;
}
} // namespace

QString Names::name(const std::string& table, qlonglong key) {
    if (table == "Factions") return faction_name(static_cast<int>(key));
    const Source* s = source(table);
    if (!s) return {};
    const QString text = *s->phrase ? phrase(QString(s->phrase).arg(key)) : QString();
    if (!text.isEmpty() || !*s->name) return text;
    // A database of another version may lack the table or a column.
    try {
        return db_.first(std::string("SELECT ") + s->name + " FROM " + s->table + " WHERE " + s->key + "=? LIMIT 1;", {key}).toString();
    } catch (const DbError&) {
        return {};
    }
}

std::map<qlonglong, QString> Names::all(const std::string& table, const std::string& key) {
    std::map<qlonglong, QString> out;
    const Source* s = source(table);
    const std::string from = " FROM " + DbManager::quoted(table) + " WHERE " + DbManager::quoted(key) + " IS NOT NULL;";
    auto read = [&](const std::string& name) {
        db_.query("SELECT " + DbManager::quoted(key) + ", " + name + from, [&](sqlite3_stmt* st) {
            QString& text = out[sqlite3_column_int64(st, 0)];
            if (text.isEmpty()) text = db_.value(st, 1).toString();
        });
    };
    try {
        read(s && *s->name ? s->name : "NULL");
    } catch (const DbError&) {
        out.clear();
        read("NULL");
    }
    if (s && *s->phrase)
        for (auto& [k, text] : out)
            if (const QString p = phrase(QString(s->phrase).arg(k)); !p.isEmpty()) text = p;
    if (table == "Factions")
        for (auto& [k, text] : out) text = faction_name(static_cast<int>(k));
    return out;
}

QString Names::meaning(const std::string& table, const std::string& column, const QVariant& value) {
    if (table == "ComponentsRegistry" && column == "component_type") {
        const ComponentType* c = component_type(value.toInt());
        return c && value.isValid() ? QString(c->name) : QString();
    }
    const Relation* r = relation_of(table, column);
    if (!r || !value.isValid() || value.toLongLong() <= 0) return {};
    const qlonglong key = value.toLongLong();
    const QString at = QString("%1 %2").arg(r->parent).arg(key);
    const QString text = name(r->parent, key);
    if (!text.isEmpty()) return at + ": " + text;
    try {
        const QVariant there = db_.first("SELECT 1 FROM " + DbManager::quoted(r->parent) + " WHERE " +
                                         DbManager::quoted(r->parent_column) + "=? LIMIT 1;", {key});
        return there.isValid() ? at : at + ": not there";
    } catch (const DbError&) {
        return {};
    }
}

} // namespace resource_manager
