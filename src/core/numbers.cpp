#include "numbers.h"
#include "relations.h"
#include "panels/form_panel.h"  // task_types()

#include <QHash>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>

namespace resource_manager {

namespace {

// References that are no foreign keys: lists inside a text, sets of rows with one number, and what
// the tables call by another name. Every column of every table was compared with the numbers there
// are, in the 1.10.64 database and in a later one with more tables.
enum class How {
    One,
    List,   // every number of a text: "248;290|340;338"
    First,  // "17466:1,17452:100": the first number between two commas
};
struct Reference { const char *table, *column, *parent; How how = How::One; };
const Reference kReferences[] = {
    {"SkillBehavior", "oomSkillID", "SkillBehavior", How::List},
    {"SkillSets", "slot1", "SkillBehavior"}, {"SkillSets", "slot2", "SkillBehavior"}, {"SkillSets", "slot3", "SkillBehavior"}, {"SkillSets", "slot4", "SkillBehavior"},
    {"PossessableComponent", "skillSet", "SkillSets"},
    {"SkillLoadLevels", "skillSetID", "SkillSets"},
    {"SkillLoadLevels", "reticleSlot1", "Objects"}, {"SkillLoadLevels", "reticleSlot2", "Objects"}, {"SkillLoadLevels", "reticleSlot3", "Objects"}, {"SkillLoadLevels", "reticleSlot4", "Objects"},
    {"SkillLoadOut", "loadLevel1", "SkillLoadLevels"}, {"SkillLoadOut", "loadLevel2", "SkillLoadLevels"}, {"SkillLoadOut", "loadLevel3", "SkillLoadLevels"},
    {"SkillLoadOut", "loadLevel4", "SkillLoadLevels"}, {"SkillLoadOut", "loadLevel5", "SkillLoadLevels"},
    {"ProjectileLauncherComponent", "skillLoadOutID", "SkillLoadOut"},
    {"ItemSets", "skillSetWith2", "ItemSetSkills"}, {"ItemSets", "skillSetWith3", "ItemSetSkills"}, {"ItemSets", "skillSetWith4", "ItemSetSkills"},
    {"ItemSets", "skillSetWith5", "ItemSetSkills"}, {"ItemSets", "skillSetWith6", "ItemSetSkills"},

    {"ItemSets", "itemIDs", "Objects", How::List}, {"ItemComponent", "subItems", "Objects", How::List}, {"ItemComponent", "currencyCosts", "Objects", How::First},
    {"ItemProxies", "proxyLOT", "Objects"}, {"ItemProxies", "itemLOT", "Objects"},
    {"ItemEggData", "chassie_type_id", "Objects"},
    {"BehaviorEffect", "meshID", "Objects"},
    {"CelebrationParameters", "backgroundObject", "Objects"},
    {"ChoiceBuildComponent", "selections", "Objects", How::List},
    {"CraftingComponent", "ObjectIDReference", "Objects"}, {"CraftingComponent", "ITEM_1_LOT", "Objects"}, {"CraftingComponent", "ITEM_2_LOT", "Objects"},
    {"CraftingComponent", "ITEM_3_LOT", "Objects"}, {"CraftingComponent", "ITEM_4_LOT", "Objects"}, {"CraftingComponent", "ITEM_5_LOT", "Objects"},
    {"JetPackPadComponent", "lotBlocker", "Objects"}, {"JetPackPadComponent", "lotWarningVolume", "Objects"},
    {"RebuildComponent", "custom_modules", "Objects", How::List}, {"RebuildSections", "requires_list", "Objects", How::List},
    {"ZoneTable", "zoneControlTemplate", "Objects"},

    {"Missions", "prereqMissionID", "Missions", How::List}, {"Missions", "randomPool", "Missions", How::List},
    {"ItemComponent", "reqPrecondition", "Preconditions", How::List}, {"ItemProxies", "PreconditionID", "Preconditions", How::List},
    {"RailActivatorComponent", "preconditions", "Preconditions", How::List}, {"genericText", "preconditions", "Preconditions", How::List},
    {"RocketLaunchpadControlComponent", "launchPrecondition", "Preconditions", How::List}, {"RocketLaunchpadControlComponent", "altLandingPrecondition", "Preconditions", How::List},
    {"ItemComponent", "delResIndex", "DeletionRestrictions"},
    {"ModularBuildComponent", "createdPhysicsID", "PhysicsComponent"},
    {"RenderComponent", "animationGroupIDs", "AnimationIndex", How::List},
    {"ZoneTable", "scriptID", "ScriptComponent"},
};

// What Preconditions.targetLOT lists, by type
const char* precondition_target(int type) {
    switch (type) {
        case 0: case 1: case 2: case 3: case 10: case 11: case 13: case 20: return "Objects";
        case 4: case 5: case 6: case 7: case 21: case 23: return "Missions";
        default: return nullptr;
    }
}

} // namespace

// Everything that has a number of its own which other rows may refer to
const std::set<Parent>& parents() {
    static const std::set<Parent> all = [] {
        std::set<Parent> out{{"MissionTasks", "uid"}, {"ItemSets", "setID"}, {"ItemSetSkills", "SkillSetID"}, {"SkillSets", "id"}, {"SkillLoadLevels", "id"}, {"SkillLoadOut", "id"},
                             {"Preconditions", "id"}, {"DeletionRestrictions", "id"}, {"PropertyTemplate", "id"}, {"MissionEmail", "ID"}, {"ZoneLoadingTips", "id"}};
        for (const Relation& r : relations()) out.insert({r.parent, r.parent_column});
        for (const ComponentType& c : component_types())
            if (*c.table) out.insert({c.table, c.key});
        return out;
    }();
    return all;
}

const char* parameter_parent(const QString& name) {
    static const QHash<QString, const char*> known = [] {
        QHash<QString, const char*> out{
            {"LOT_ID", "Objects"}, {"consume_lot", "Objects"}, {"templateID", "Objects"}, {"buff_id", "BuffDefinitions"}, {"target_has_buff", "BuffDefinitions"},
            {"effect_id", "BehaviorEffect"}, {"warning_effect_id", "BehaviorEffect"}, {"mapID", "ZoneTable"}, {"set_id", "SkillSets"}, {"behavior", "BehaviorTemplate"},
            {"bahavior 2", "BehaviorTemplate"}};
        for (const char* n : {"action", "action_consumed", "action_failed", "action_false", "action_not_consumed", "action_true", "air_action", "blocked action", "blocked_action",
                              "break_action", "chain_action", "double_jump_action", "falling_action", "ground_action", "hit_action", "hit_action_enemy", "hit_action_faction",
                              "jetpack_action", "jump_action", "miss action", "moving_action", "on_fail_armor", "on_fail_blocked", "on_fail_immune", "on_success", "spawn_fail_action",
                              "start_action", "timeout_action"})
            out.insert(n, "BehaviorTemplate");
        return out;
    }();
    if (const auto it = known.constFind(name); it != known.constEnd()) return *it;
    return name.startsWith("behavior ") ? "BehaviorTemplate" : nullptr;  // "behavior 1", "behavior 2", ...
}

bool fixed_number(const std::string& table, qlonglong n) {
    // The default skill, skunk stink, build mode, the boost and the smash of a car, the roller's projectile
    return table == "SkillBehavior" && (n == 1 || n == 35 || n == 187 || n == 583 || n == 594 || n == 1348);
}

Numbers::Numbers(const NewNumbers& all, int source) {
    for (const auto& [key, to] : all)
        if (std::get<0>(key) == source) to_[std::get<1>(key)][std::get<2>(key)] = to;
}

const qlonglong* Numbers::find(const std::string& table, qlonglong number) const {
    const auto it = to_.find(table);
    if (it == to_.end()) return nullptr;
    const auto to = it->second.find(number);
    return to == it->second.end() ? nullptr : &to->second;
}

void Numbers::change(const std::string& table, const std::vector<std::string>& columns, std::vector<QVariant>& row) const {
    if (to_.empty()) return;
    auto at = [&](const char* column) {
        const auto it = std::find(columns.begin(), columns.end(), column);
        return it == columns.end() ? static_cast<QVariant*>(nullptr) : &row[static_cast<size_t>(it - columns.begin())];
    };
    // Before their own numbers change, since these depend on another column
    if (table == "BehaviorParameter") {  // the largest table by far
        const QVariant* name = at("parameterID");
        QVariant* value = at("value");
        if (const char* parent = name && value ? parameter_parent(name->toString()) : nullptr) one(parent, *value);
        if (QVariant* of = at("behaviorID")) one("BehaviorTemplate", *of);
        return;
    }
    if (table == "ComponentsRegistry") {
        const QVariant* type = at("component_type");
        const ComponentType* c = type ? component_type(type->toInt()) : nullptr;
        if (QVariant* id = at("component_id"); id && c && *c->table) one(c->table, *id);
    }
    if (table == "MissionTasks") {
        const QVariant* type = at("taskType");
        for (const TaskType& t : task_types())
            if (type && type->toInt() == t.type) {
                if (QVariant* v = at("target"); v && t.target && *t.target) one(t.target, *v);
                if (QVariant* v = at("targetGroup"); v && t.group && *t.group) list(t.group, *v);
                if (QVariant* v = at("taskParam1"); v && t.param && *t.param) list(t.param, *v);
            }
    }
    if (table == "Preconditions") {
        const QVariant* type = at("type");
        const char* parent = type && type->isValid() ? precondition_target(type->toInt()) : nullptr;
        if (QVariant* v = at("targetLOT"); v && parent) list(parent, *v);
    }
    if (table == "DeletionRestrictions") {
        const QVariant* type = at("checkType");
        if (QVariant* v = at("ids"); v && type && type->isValid() && type->toInt() == 0) list("Objects", *v);
    }
    if (table == "Rewards") {
        const QVariant* type = at("RewardType");
        if (QVariant* v = at("value"); v && type && type->isValid() && type->toInt() == 0) one("Objects", *v);
    }
    if (table == "BuffParameters") {  // skill, how often, seconds between, stacks; and again
        const QVariant* name = at("ParameterName");
        if (QVariant* v = at("StringValue"); v && name && name->toString() == "overtime") firsts("SkillBehavior", *v, 4);
    }
    for (const Reference& r : kReferences)
        if (table == r.table)
            if (QVariant* v = at(r.column)) {
                if (r.how == How::One) one(r.parent, *v);
                if (r.how == How::List) list(r.parent, *v);
                if (r.how == How::First) firsts(r.parent, *v, 1);
            }
    for (size_t i = 0; i < columns.size(); ++i) {
        if (const Relation* r = relation_of(table, columns[i])) one(r->parent, row[i]);
        else if (parents().contains({table, columns[i]})) one(table, row[i]);
    }
}

std::string Numbers::phrase(const std::string& id) const {
    const size_t first = id.find('_'), second = id.find('_', first == std::string::npos ? first : first + 1);
    if (to_.empty() || second == std::string::npos) return id;
    bool number = false;
    const qlonglong old = QString::fromStdString(id.substr(first + 1, second - first - 1)).toLongLong(&number);
    std::string table = id.substr(0, first);
    if (const Relation* r = relation_of(table, "id")) table = r->parent;  // MissionText: of the mission
    const qlonglong* to = number ? find(table, old) : nullptr;
    return to ? id.substr(0, first + 1) + std::to_string(*to) + id.substr(second) : id;
}

void Numbers::one(const std::string& table, QVariant& value) const {
    if (!value.isValid()) return;
    const qlonglong* to = find(table, value.toLongLong());
    if (!to) return;
    // Parameters of behaviors are all kept as floats
    if (value.typeId() == QMetaType::Double) value = static_cast<double>(*to);
    else value = *to;
}

void Numbers::list(const std::string& table, QVariant& value) const {
    if (!to_.contains(table) || value.typeId() != QMetaType::QString) return one(table, value);
    static const QRegularExpression number("\\d+");
    const QString text = value.toString();
    QString out;
    qsizetype done = 0;
    for (auto m = number.globalMatch(text); m.hasNext();) {
        const auto found = m.next();
        const qlonglong* to = find(table, found.captured().toLongLong());
        if (!to) continue;
        out += text.mid(done, found.capturedStart() - done) + QString::number(*to);
        done = found.capturedEnd();
    }
    if (done) value = out + text.mid(done);
}

void Numbers::firsts(const std::string& table, QVariant& value, int every) const {
    if (!to_.contains(table) || value.typeId() != QMetaType::QString) return one(table, value);
    QStringList parts = value.toString().split(',');
    for (qsizetype i = 0; i < parts.size(); i += every) {
        const qsizetype end = parts[i].indexOf(':') < 0 ? parts[i].size() : parts[i].indexOf(':');
        QVariant number = parts[i].left(end);
        list(table, number);
        parts[i] = number.toString() + parts[i].mid(end);
    }
    value = parts.join(',');
}

} // namespace resource_manager
