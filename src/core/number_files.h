#pragma once
// number_files.h — skill numbers in the files of a client: scripts, zones, triggers.
//
// Changed is what can only mean a skill: "skillID = 1250", CONSTANTS["CANNON_SKILL"] = 1250, the
// trigger command CastSkill, the waypoint action castskill, settings like skillNum; and the objects
// that a zone places. Any other place in a script that has one of the numbers is only reported.

#include "numbers.h"

#include <QByteArray>
#include <QString>
#include <vector>

namespace resource_manager {

struct NumberUse {
    QString file, where;  // the line or the object
    std::string table;    // of the thing
    qlonglong from = 0, to = 0;
    bool changed = false;
    QString text;         // the line; or why the file was left alone
};

// Whether a file of this name can have numbers in it.
bool has_numbers(const QString& name);
// The file with the new numbers. Adds what it found to `uses`.
QByteArray with_numbers(const QString& name, const QByteArray& bytes, const Numbers& numbers, std::vector<NumberUse>& uses);

} // namespace resource_manager
