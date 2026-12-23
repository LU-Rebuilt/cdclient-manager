#pragma once
// relations.h — what CDClient columns refer to. The database itself does not say.
//
// The list was made from the column names and checked against 1.10.64: nearly every value is
// found in the parent table. Where some are not, those rows are broken in the game's own data.

#include "db_manager.h"
#include "locale_file.h"

#include <QString>
#include <map>

namespace cdclient_manager {

struct Relation {
    const char *table, *column;          // the column that refers ...
    const char *parent, *parent_column;  // ... to this one
};
const std::vector<Relation>& relations();
const Relation* relation_of(const std::string& table, const std::string& column);

// ComponentsRegistry.component_type. table: where component_id is found, or "" when the
// component has no data of its own. Matched by which table holds the ids in 1.10.64.
struct ComponentType { int type; const char *name, *table, *key; };
const std::vector<ComponentType>& component_types();
const ComponentType* component_type(int type);

// Factions have no names in the client's database. These are LEGO's own notes, shortened; empty
// for the others.
const char* faction_name(int faction);

// The names of things: from the row itself, or from the client's locale.xml when loaded.
class Names {
public:
    explicit Names(DbManager& db) : db_(db) {}

    LocaleFile& locale() { return locale_; }
    // Which language names are shown in; empty = the first one of the file.
    void set_language(const QString& language) { language_ = language; }
    const QString& language() const { return language_; }
    QString phrase(const QString& id) const { return locale_.text(id, language_); }

    // The name of a row by its table and key, or empty.
    QString name(const std::string& table, qlonglong key);
    // Every key of a table with its name, in one query.
    std::map<qlonglong, QString> all(const std::string& table, const std::string& key);
    // What a cell refers to: "Objects 1727: Stromling", "Objects 1727: not there", or empty.
    QString meaning(const std::string& table, const std::string& column, const QVariant& value);

private:
    DbManager& db_;
    LocaleFile locale_;
    QString language_;
};

} // namespace cdclient_manager
