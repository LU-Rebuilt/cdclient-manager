#pragma once
// columns.h — what every table and column of the database is, from columns.json: what it does in the
// game, its unit, what its numbers mean, who reads it, and how sure that is.

#include <QString>
#include <QVariant>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace resource_manager {

struct ColumnHelp {
    QString about, unit;
    std::vector<std::pair<QString, QString>> values;  // value -> meaning, in order
    QString refers;                                   // "Objects.id"
    QString used;                                     // client, server, both or nothing
    QString sure;                                     // code, data, server or guess
    QString source;
};
struct TableHelp {
    QString about;  // what a row is
    std::map<std::string, ColumnHelp> columns;
};

const std::map<std::string, TableHelp>& column_help();
const TableHelp* help_of(const std::string& table);
const ColumnHelp* help_of(const std::string& table, const std::string& column);
// What it does, in one line; "Guess: ..." when it is one.
QString about_text(const ColumnHelp& help);
// Rich text for a tooltip, or empty.
QString help_text(const std::string& table, const std::string& column);
// What a number stands for, such as "aggressive"; for a list in a text all of them. Empty when it stands for nothing.
QString value_meaning(const std::string& table, const std::string& column, const QVariant& value);

} // namespace resource_manager
