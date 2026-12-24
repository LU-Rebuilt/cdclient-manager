#pragma once
// mission_graph.h — which mission needs which, and what is wrong with that: missions nobody can
// start, or nobody gives.

#include "relations.h"

#include <functional>
#include <set>

namespace resource_manager {

// Missions.prereqMissionID, as the client reads it: "1203,(1691|1669)" is 1203 and one of the two;
// , & ; are "and", | is "or", ^ is "one of both", ! and ~ are "not". There is no precedence: from
// left to right. "236:2" asks for state 2 (being done) in place of 8 (done once).
struct Prerequisite {
    qlonglong mission;
    int state;
    bool optional;  // another one can do in its place
};
std::vector<Prerequisite> prerequisites(const QString& expression);
bool prerequisites_met(const QString& expression, const std::function<bool(qlonglong mission, int state)>& is_met);

struct MissionNode {
    QString name;
    bool is_mission = true;  // or an achievement
    qlonglong giver = 0, receiver = 0;
    std::vector<qlonglong> offered_by;  // objects whose mission list offers it
    QString expression;
    std::vector<Prerequisite> needs;
    std::vector<qlonglong> needed_by;
    bool can_start = false;  // everything it needs can be had
};

struct MissionProblem {
    qlonglong mission;
    QString text;
};

struct MissionGraph {
    std::map<qlonglong, MissionNode> missions;
    std::vector<MissionProblem> problems;
};
// Throws DbError.
MissionGraph read_missions(DbManager& db, Names& names);

} // namespace resource_manager
