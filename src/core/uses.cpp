#include "uses.h"
#include "merge.h"  // rows_of_thing()

#include <QDirIterator>
#include <QFile>
#include <algorithm>
#include <map>
#include <set>

namespace resource_manager {

std::vector<Use> uses_of(DbManager& db, Names& names, const std::string& parent, qlonglong number) {
    std::vector<Use> out;
    if (!db.is_open() || number <= 0) return out;
    // What gets another number when the thing does, names it
    Numbers other;
    other.set(parent, number, -number);
    std::map<std::string, std::vector<std::string>> columns;
    for (const auto& t : db.table_names())
        if (!t.starts_with("_") && !t.starts_with("sqlite_")) columns[t] = db.column_names(t);
    std::set<std::pair<std::string, std::string>> own;
    for (const auto& o : rows_of_thing(parent, columns)) own.insert(o);

    auto title = [&](const std::string& table, qlonglong key) {
        const QString name = names.name(table, key);
        const char* kind = table == "Objects" ? "Object" : table == "Missions" ? "Mission" : table == "SkillBehavior" ? "Skill" : table == "BehaviorTemplate" ? "Behavior" : table.c_str();
        return QString("%1 %2").arg(kind).arg(key) + (name.isEmpty() ? "" : ": " + name);
    };
    auto belongs = [&](Use& use, const std::vector<std::string>& cols, const std::vector<QVariant>& row) {
        // A component: to the objects that have it
        for (const ComponentType& c : component_types()) {
            if (use.table != c.table || !columns.contains("ComponentsRegistry")) continue;
            const auto at = std::find(cols.begin(), cols.end(), c.key);
            if (at == cols.end()) continue;
            const std::vector<QVariant> which{c.type, row[static_cast<size_t>(at - cols.begin())]};
            const QVariant first = db.first("SELECT id FROM ComponentsRegistry WHERE component_type=? AND component_id=? ORDER BY id LIMIT 1;", which);
            if (!first.isValid()) continue;
            use.owner = "Objects";
            use.key = first.toLongLong();
            use.title = title(use.owner, use.key);
            if (const int more = db.first("SELECT COUNT(DISTINCT id) - 1 FROM ComponentsRegistry WHERE component_type=? AND component_id=?;", which).toInt(); more > 0) use.title += QString(" and %1 more").arg(more);
            return;
        }
        if (use.table == "ItemSetSkills" && use.column != "SkillSetID" && columns.contains("ItemSets")) {
            for (const char* with : {"skillSetWith2", "skillSetWith3", "skillSetWith4", "skillSetWith5", "skillSetWith6"}) {
                const auto& of = columns["ItemSets"];
                if (std::find(of.begin(), of.end(), with) == of.end()) continue;
                const QVariant set = db.first(std::string("SELECT setID FROM ItemSets WHERE ") + with + "=? LIMIT 1;", {row[static_cast<size_t>(std::find(cols.begin(), cols.end(), "SkillSetID") - cols.begin())]});
                if (!set.isValid()) continue;
                use.owner = "ItemSets";
                use.key = set.toLongLong();
                use.title = title(use.owner, use.key) + QString(", with %1 worn").arg(with + 12);
                return;
            }
        }
        // The thing its first number is of: the item set of a bonus, the mission of a task
        for (size_t i = 0; i < cols.size(); ++i) {
            if (cols[i] == use.column || !row[i].isValid()) continue;
            const Relation* r = relation_of(use.table, cols[i]);
            const bool itself = parents().contains({use.table, cols[i]});
            if (!r && !itself) continue;
            if (r && i > 1) continue;
            use.owner = r ? r->parent : use.table;
            use.key = row[i].toLongLong();
            use.title = title(use.owner, use.key);
            return;
        }
        use.title = QString::fromStdString(use.table + "." + cols.front() + " ") + DbManager::display(row.front());
    };

    const std::string n = std::to_string(number);
    for (const auto& [table, cols] : columns) {
        std::string filter;
        for (const auto& c : cols) {
            if (own.contains({table, c})) continue;
            const std::string q = DbManager::quoted(c);
            filter += (filter.empty() ? "" : " OR ") + q + "=" + n + " OR (typeof(" + q + ")='text' AND " + q + " LIKE '%" + n + "%')";
        }
        if (filter.empty()) continue;
        struct Found { int64_t rowid; std::vector<QVariant> row; };
        std::vector<Found> found;
        db.query("SELECT rowid, * FROM " + DbManager::quoted(table) + " WHERE " + filter + ";", [&](sqlite3_stmt* s) {
            Found f{sqlite3_column_int64(s, 0), {}};
            for (size_t i = 0; i < cols.size(); ++i) f.row.push_back(db.value(s, static_cast<int>(i) + 1));
            found.push_back(std::move(f));
        });
        for (const Found& f : found) {
            auto now = f.row;
            other.change(table, cols, now);
            for (size_t i = 0; i < cols.size(); ++i) {
                if (now[i] == f.row[i] || own.contains({table, cols[i]})) continue;
                Use use{table, cols[i], f.rowid, DbManager::display(f.row[i]), {}, 0, {}};
                belongs(use, cols, f.row);
                out.push_back(std::move(use));
            }
        }
    }
    return out;
}

std::vector<qlonglong> skills_with_behavior(DbManager& db, qlonglong behavior) {
    std::map<qlonglong, std::vector<qlonglong>> above;
    for (const char* table : {"BehaviorParameter", "SkillBehavior"})
        if (!db.has_table(table)) return {};
    db.query("SELECT behaviorID, parameterID, value FROM BehaviorParameter WHERE value > 0;", [&](sqlite3_stmt* s) {
        const char* parent = parameter_parent(db.text(s, 1));
        if (parent && std::string(parent) == "BehaviorTemplate") above[sqlite3_column_int64(s, 2)].push_back(sqlite3_column_int64(s, 0));
    });
    std::set<qlonglong> seen{behavior};
    std::vector<qlonglong> next{behavior};
    while (!next.empty()) {
        const qlonglong b = next.back();
        next.pop_back();
        if (const auto it = above.find(b); it != above.end())
            for (qlonglong up : it->second)
                if (seen.insert(up).second) next.push_back(up);
    }
    std::vector<qlonglong> out;
    db.query("SELECT skillID, behaviorID FROM SkillBehavior ORDER BY skillID;", [&](sqlite3_stmt* s) {
        if (seen.contains(sqlite3_column_int64(s, 1))) out.push_back(sqlite3_column_int64(s, 0));
    });
    return out;
}

std::vector<NumberUse> file_uses(const QString& res, const std::string& parent, qlonglong number) {
    std::vector<NumberUse> out;
    Numbers same;
    same.set(parent, number, number);
    for (const char* below : {"/scripts", "/maps"})
        for (QDirIterator it(res + below, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            const QString path = it.next();
            if (!has_numbers(path)) continue;
            QFile in(path);
            if (in.open(QIODevice::ReadOnly)) with_numbers(path.mid(res.size() + 1), in.readAll(), same, out);
        }
    std::erase_if(out, [](const NumberUse& u) { return u.table.empty(); });  // files that cannot be read
    std::stable_sort(out.begin(), out.end(), [](const NumberUse& a, const NumberUse& b) { return a.changed > b.changed; });
    return out;
}

} // namespace resource_manager
