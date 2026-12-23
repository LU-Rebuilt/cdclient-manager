#pragma once
// relations.h — what CDClient columns refer to. The database itself does not say.
//
// The list was made from the column names and checked against 1.10.64: nearly every value is
// found in the parent table. Where some are not, those rows are broken in the game's own data.

#include "db_manager.h"

#include <QHash>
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

// The names of things: from the row itself, or from the client's locale.xml when loaded.
class Names {
public:
    explicit Names(DbManager& db) : db_(db) {}

    // Throws DbError if the file cannot be read. Uses the first locale listed (en_US).
    void load_locale(const QString& path);
    bool has_locale() const { return !phrases_.isEmpty(); }
    QString phrase(const QString& id) const { return phrases_.value(id); }

    // The name of a row by its table and key, or empty.
    QString name(const std::string& table, qlonglong key);
    // Every key of a table with its name, in one query.
    std::map<qlonglong, QString> all(const std::string& table, const std::string& key);
    // What a cell refers to: "Objects 1727: Stromling", "Objects 1727: not there", or empty.
    QString meaning(const std::string& table, const std::string& column, const QVariant& value);

private:
    DbManager& db_;
    QHash<QString, QString> phrases_;
};

} // namespace cdclient_manager
