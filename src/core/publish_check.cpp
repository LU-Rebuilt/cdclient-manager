#include "publish_check.h"
#include "checks.h"
#include "client_files.h"
#include "client_mods.h"
#include "compare.h"
#include "locale_file.h"
#include "lua_code.h"
#include "mission_graph.h"
#include "model_animations.h"
#include "numbers.h"
#include "package.h"
#include "scripts.h"
#include "zone_edit.h"
#include "zone_files.h"

#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_texture.h"
#include "microsoft/dds/dds_reader.h"
#include "netdevil/zone/luz/luz_reader.h"

#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

namespace resource_manager {

using Level = Finding::Level;

int BrokenReferences::fresh() const { return static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const Row& r) { return r.fresh; })); }

std::vector<BrokenReferences> broken_references(DbManager& db, DbManager* old) {
    std::vector<BrokenReferences> out;
    auto look = [&](const QString& title, const std::string& table, const std::string& sql) {
        BrokenReferences found{title, table, {}};
        try {
            db.query(sql, [&](sqlite3_stmt* s) { found.rows.push_back({sqlite3_column_int64(s, 0), db.value(s, 1), db.value(s, 2), false}); });
        } catch (const DbError&) { return; }  // a version without that table or column
        if (found.rows.empty()) return;
        if (old) {
            std::map<QString, int> before;
            const auto name = [](const QVariant& value, const QVariant& first) { return DbManager::display(value) + QChar(0x1f) + DbManager::display(first); };
            try {
                old->query(sql, [&](sqlite3_stmt* s) { ++before[name(old->value(s, 1), old->value(s, 2))]; });
            } catch (const DbError&) {}
            for (auto& r : found.rows) {
                const auto it = before.find(name(r.value, r.first));
                r.fresh = it == before.end() || it->second-- <= 0;
            }
        }
        out.push_back(std::move(found));
    };
    for (const Relation& r : relations()) {
        const std::string column = DbManager::quoted(r.column);
        const auto names = db.column_names(r.table);
        if (names.empty()) continue;
        // 0 and -1 stand for "none" in many columns.
        look(QString("%1.%2 → %3 that is not there").arg(r.table, r.column, r.parent), r.table,
             "SELECT rowid, " + column + ", " + DbManager::quoted(names.front()) + " FROM " + DbManager::quoted(r.table) + " WHERE " +
             column + " NOT IN (0, -1) AND " + column + " NOT IN (SELECT " + DbManager::quoted(r.parent_column) + " FROM " +
             DbManager::quoted(r.parent) + " WHERE " + DbManager::quoted(r.parent_column) + " IS NOT NULL);");
    }
    for (const ComponentType& c : component_types()) {
        if (!*c.table) continue;
        look(QString("Component %1 (%2) → %3 that is not there").arg(c.type).arg(c.name, c.table), "ComponentsRegistry",
             "SELECT rowid, component_id, id FROM ComponentsRegistry WHERE component_type=" + std::to_string(c.type) +
             " AND component_id > 0 AND component_id NOT IN (SELECT " + DbManager::quoted(c.key) + " FROM " + DbManager::quoted(c.table) +
             " WHERE " + DbManager::quoted(c.key) + " IS NOT NULL);");
    }
    return out;
}

namespace {

// Behaviors whose parameters name something that is not there: behavior, parameter, value, table
std::set<std::tuple<qlonglong, QString, qlonglong, std::string>> broken_parameters(DbManager& db) {
    std::map<std::string, std::set<qlonglong>> known;
    for (const char* table : {"Objects", "BuffDefinitions", "BehaviorEffect", "ZoneTable", "SkillSets", "BehaviorTemplate"})
        for (const Parent& p : parents()) {
            if (p.table != table || !db.has_table(table)) continue;
            db.query("SELECT DISTINCT " + DbManager::quoted(p.column) + " FROM " + DbManager::quoted(table) + ";", [&](sqlite3_stmt* s) { known[table].insert(sqlite3_column_int64(s, 0)); });
        }
    std::set<std::tuple<qlonglong, QString, qlonglong, std::string>> out;
    if (!db.has_table("BehaviorParameter")) return out;
    db.query("SELECT behaviorID, parameterID, value FROM BehaviorParameter WHERE value > 0;", [&](sqlite3_stmt* s) {
        const QString name = db.text(s, 1);
        const char* table = parameter_parent(name);
        const qlonglong value = sqlite3_column_int64(s, 2);
        if (table && known.contains(table) && !known.at(table).contains(value)) out.emplace(sqlite3_column_int64(s, 0), name, value, table);
    });
    return out;
}

// Things of which there are several with one number: table and number
std::set<std::pair<std::string, qlonglong>> doubles(DbManager& db, const std::string& table, const std::string& column) {
    std::set<std::pair<std::string, qlonglong>> out;
    db.query("SELECT " + DbManager::quoted(column) + " FROM " + DbManager::quoted(table) + " WHERE " + DbManager::quoted(column) + " IS NOT NULL GROUP BY 1 HAVING COUNT(*) > 1;",
             [&](sqlite3_stmt* s) { out.emplace(table, sqlite3_column_int64(s, 0)); });
    return out;
}

// "" if the game can read it
QString fault_in(const QString& path) {
    const QByteArray bytes = file_bytes(path);
    if (bytes.isEmpty()) return "is empty";
    const std::span<const uint8_t> data(reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size()));
    const QString kind = QFileInfo(path).suffix().toLower();
    try {
        if (kind == "nif") lu::assets::nif_parse(data);
        else if (kind == "luz") lu::assets::luz_parse(data);
        else if (kind == "lua") {
            if (!bytes.startsWith("\x1bLua"))
                if (const auto error = read_lua(ScriptText(bytes).text()).error) return QString("has a mistake in line %1: %2").arg(error->line).arg(error->text);
        }
        else if (kind == "dds") {
            const auto dds = lu::assets::dds_parse_header(data);
            auto power = [](auto n) { return n > 0 && (n & (n - 1)) == 0; };
            if (!power(dds.width) || !power(dds.height)) return QString("is %1 x %2. The game's pictures have sizes such as 64, 128 or 256").arg(dds.width).arg(dds.height);
        }
    } catch (const std::exception& e) {
        return "cannot be read: " + QString::fromUtf8(e.what());
    }
    return {};
}

} // namespace

std::vector<Finding> check_before_publishing(DbManager& db, Names& names, const std::string& before, const std::function<void(const QString&)>& step) {
    std::vector<Finding> out;
    auto next = [&](const char* what) { if (step) step(what); };
    auto add = [&](Level level, const QString& what, const QString& text, const std::string& table = {}, qlonglong key = -1, qlonglong rowid = -1) { out.push_back({level, what, text, table, key, rowid}); };
    auto called = [&](const std::string& table, qlonglong number) {
        const QString name = names.name(table, number);
        return name.isEmpty() ? QString::number(number) : QString("%1 (%2)").arg(name).arg(number);
    };
    DbManager old;
    old.open(before, false);

    next("What was changed");
    const QString locale = names.locale().is_loaded() ? names.locale().path() : QString(), locale_before = locale.isEmpty() ? QString() : backup_of_locale(locale);
    const bool texts = !locale_before.isEmpty() && QFileInfo::exists(locale_before);
    const ModPackage mod = make_package(before, db.path(), texts ? locale_before : QString(), texts ? locale : QString());
    const QString res = res_folder(db.path());
    std::vector<std::pair<QString, QString>> files;  // of the mod: where it goes, and where it is
    if (!res.isEmpty()) {
        const ClientMods client(QFileInfo(res).absolutePath());
        for (const QString& f : client.own_files()) files.emplace_back(f, client.own_file(f));
        for (const QString& f : files_named(mod, old, res).first)
            if (std::none_of(files.begin(), files.end(), [&](const auto& x) { return x.first.compare(f, Qt::CaseInsensitive) == 0; })) files.emplace_back(f, QDir(res).filePath(f.mid(4)));
    }
    std::set<std::string> tables;
    std::set<qlonglong> added, gone;  // objects
    for (const auto& r : mod.rows) {
        tables.insert(r.table);
        if (r.table != "Objects" || r.kind == MergeItem::Kind::Edit) continue;
        for (const auto& [name, value] : r.row) if (name == "id") (r.kind == MergeItem::Kind::Add ? added : gone).insert(value.toLongLong());
    }
    if (mod.rows.empty() && mod.texts.empty() && files.empty()) {
        add(Level::Note, "Nothing was changed", "There is no difference to the backup made when the database was first opened here.");
        return out;
    }
    add(Level::Note, "What goes to others", QString("%1 rows in %2 tables, %3 texts, %4 files").arg(mod.rows.size()).arg(tables.size()).arg(mod.texts.size()).arg(files.size()));

    next("References");
    for (const auto& b : broken_references(db, &old))
        for (const auto& r : b.rows)
            if (r.fresh) add(Level::Wrong, "Names something that is not there", QString("%1: %2, in the row of %3").arg(b.title, DbManager::display(r.value), DbManager::display(r.first)), b.table, -1, r.rowid);
    {
        const auto was = broken_parameters(old);
        for (const auto& p : broken_parameters(db))
            if (!was.contains(p))
                add(Level::Wrong, "Names something that is not there", QString("Behavior %1, %2: %3 is not in %4").arg(std::get<0>(p)).arg(std::get<1>(p)).arg(std::get<2>(p)).arg(QString::fromStdString(std::get<3>(p))), "BehaviorTemplate", std::get<0>(p));
    }
    for (const Parent& p : parents()) {
        if (!tables.contains(p.table) || !db.has_table(p.table) || !old.has_table(p.table)) continue;
        const auto was = doubles(old, p.table, p.column);
        if (!was.empty()) continue;  // several rows for one thing are usual there
        for (const auto& [table, number] : doubles(db, p.table, p.column))
            add(Level::Wrong, "Two things with one number", QString("%1.%2 has %3 more than once").arg(QString::fromStdString(table), QString::fromStdString(p.column)).arg(number), table, number);
    }

    next("What is missing");
    auto fresh = [&](ListRows (*read)(DbManager&, Names&), Level level, const QString& what, const std::string& table, const std::function<QString(const std::vector<QVariant>&, Level&)>& text, size_t number = 0) {
        ListRows rows;
        try {
            rows = read(db, names);
        } catch (const DbError&) { return; }
        if (rows.columns.empty() || rows.columns.back().title != "New") return;
        for (const auto& row : rows.rows) {
            if (row.back().toString().isEmpty()) continue;
            Level here = level;
            const QString says = text(row, here);
            if (!says.isEmpty()) add(here, what, says, table, table.empty() ? -1 : row[number].toLongLong());
        }
    };
    fresh(find_missing_files, Level::Wrong, "A file that is not there", "Objects", [&](const auto& r, Level& level) {
        if (r[4].toString() != "nothing") level = Level::Look;
        return QString("%1, %2: %3%4").arg(called("Objects", r[0].toLongLong()), r[2].toString().toLower(), r[3].toString(), r[4].toString() == "nothing" ? QString() : " is there " + r[4].toString());
    });
    fresh(find_missing_icons, Level::Wrong, "A file that is not there", "Icons", [&](const auto& r, Level& level) {
        if (r[2].toString().startsWith("only as")) level = Level::Look;
        return QString("Icon %1: %2 (%3)").arg(r[0].toString(), DbManager::display(r[1]), r[2].toString());
    });
    fresh(find_nameless, Level::Wrong, "A name that is not there", "", [&](const auto& r, Level&) { return QString("%1 %2: %3 is not in the game text").arg(r[0].toString(), r[1].toString(), r[3].toString()); });
    fresh(find_missing_texts, Level::Look, "Not in every language", "", [&](const auto& r, Level&) { return QString("%1 is missing in %2").arg(r[0].toString(), r[1].toString()); });
    fresh(find_empty_shops, Level::Look, "A shop without goods", "Objects", [&](const auto& r, Level&) { return called("Objects", r[0].toLongLong()); });
    fresh(find_unobtainable, Level::Look, "An item that nothing gives", "Objects", [&](const auto& r, Level&) { return called("Objects", r[0].toLongLong()); });

    if (db.has_table("Missions") && (tables.contains("Missions") || tables.contains("MissionNPCComponent") || tables.contains("ComponentsRegistry") || tables.contains("Objects")))
        try {
            next("Missions");
            Names old_names(old);
            std::set<std::pair<qlonglong, QString>> was;
            for (const auto& p : read_missions(old, old_names).problems) was.emplace(p.mission, p.text);
            for (const auto& p : read_missions(db, names).problems)
                if (!was.contains({p.mission, p.text})) add(Level::Look, "A mission with a problem", QString("%1: %2").arg(called("Missions", p.mission), p.text), "Missions", p.mission);
        } catch (const DbError&) {}  // a version without those columns

    if (!files.empty()) next("Files");
    std::optional<lu::assets::NifTextureFinder> textures;
    if (!res.isEmpty()) textures.emplace(std::filesystem::path(res.toStdU16String()));
    std::set<qlonglong> objects;
    db.query("SELECT id FROM Objects;", [&](sqlite3_stmt* s) { objects.insert(sqlite3_column_int64(s, 0)); });
    bool zones = false, server_scripts = false;
    for (const auto& [place, path] : files) {
        QString why;
        if (allowed_file(place, &why).isEmpty()) add(Level::Wrong, "A file that cannot go along", why);
        if (std::any_of(place.begin(), place.end(), [](QChar c) { return c.unicode() > 126; })) add(Level::Wrong, "A file that cannot go along", place + ": letters such as ä or é in a file name do not work everywhere");
        if (const QString folder = QFileInfo(QDir(res).filePath(place.mid(4))).absolutePath(); QFileInfo(folder + "/_loc").isDir())
            for (const QString& language : QDir(folder + "/_loc").entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                if (QFileInfo::exists(folder + "/_loc/" + language + "/" + QFileInfo(place).fileName()))
                    add(Level::Look, "Another file for one language", QString("%1: with %2 the game takes the one in _loc/%2 instead").arg(place, language));
        try {
            if (const QString fault = fault_in(path); !fault.isEmpty()) {
                add(fault.startsWith("is ") && !fault.startsWith("is empty") ? Level::Look : Level::Wrong, "A file with a fault", place + " " + fault);
                continue;
            }
            const QString in_client = QDir(res).filePath(place.mid(4));
            if (place.endsWith(".nif", Qt::CaseInsensitive)) {
                const std::filesystem::path at(in_client.toStdU16String());
                std::set<std::string> told;
                for (const auto& s : lu::assets::nif_parse(nif_viewer::bytesOf(path)).textures)
                    if (!s.filename.empty() && !textures->find(at, s.filename) && told.insert(s.filename).second)
                        add(Level::Look, "A texture that is not there", place + ": " + QString::fromStdString(s.filename));
            }
            if (place.endsWith(".lvl", Qt::CaseInsensitive)) {
                zones = true;
                // The game's own scenes have a few of these
                std::set<quint64> own;
                if (const auto was = ClientMods(QFileInfo(res).absolutePath()).before(place)) for (const ScenePlace& p : read_scene(*was)) own.insert(p.id);
                for (const ScenePlace& p : read_scene(file_bytes(path)))
                    if (p.lot > 0 && !objects.contains(p.lot) && !own.contains(p.id))
                        add(Level::Wrong, "A zone with an object that is not there", QString("%1: object %2").arg(place).arg(p.lot));
            }
            zones |= place.endsWith(".luz", Qt::CaseInsensitive);
            server_scripts |= place.contains("server", Qt::CaseInsensitive) && place.endsWith(".lua", Qt::CaseInsensitive);
        } catch (const std::exception& e) {
            add(Level::Wrong, "A file with a fault", place + " " + QString::fromUtf8(e.what()));
        }
    }
    if ((!gone.empty() || !added.empty()) && !res.isEmpty()) {
        next("Zones");
        ZoneAtlas atlas;
        std::set<qlonglong> placed;
        std::map<qlonglong, std::set<QString>> still;
        for (const auto& z : atlas.zones(db, res))
            for (const Placement& p : z.file->placements) {
                placed.insert(p.lot);
                if (gone.contains(p.lot) && !objects.contains(p.lot)) still[p.lot].insert(names.name("ZoneTable", z.zone));
            }
        for (const auto& [lot, where] : still) add(Level::Wrong, "A zone with an object that is not there", QString("Object %1 was taken out, and still stands in %2").arg(lot).arg(QStringList(where.begin(), where.end()).join(", ")));
        for (const qlonglong lot : added) {
            // People and enemies; an item is in a bag, and a script can make anything
            if (placed.contains(lot) || !db.first("SELECT 1 FROM ComponentsRegistry WHERE id=? AND component_type IN (16, 60, 73) LIMIT 1;", {lot}).isValid()) continue;
            add(Level::Look, "Stands in no zone", called("Objects", lot) + ". Put it into one on its page, under Where it stands", "Objects", lot);
        }
    }

    next("Export");
    if (!db.is_1252())
        for (const auto& r : mod.rows) {
            auto letters = [&](const std::string& column, const QVariant& value) {
                if (value.typeId() != QMetaType::QString) return;
                try {
                    DbManager::to_1252(value.toString());
                } catch (const DbError&) {
                    add(Level::Wrong, "Letters the game does not have", QString("%1.%2: %3").arg(QString::fromStdString(r.table), QString::fromStdString(column), value.toString().left(80)));
                }
            };
            if (r.kind == MergeItem::Kind::Add) for (const auto& [name, value] : r.row) letters(name, value);
            for (const auto& c : r.cells) letters(c.column, c.after);
        }
    if (!mod.rows.empty()) add(Level::Note, "For a server", "Its database needs the same rows: Changes & Checks > Save for server…");
    if (zones) add(Level::Note, "For a server", "It reads the zone files too, so it needs the changed ones");
    if (server_scripts) add(Level::Note, "For a server", "Servers such as DarkflameServer have their scripts in C++, so a changed server script does nothing there");
    std::stable_sort(out.begin(), out.end(), [](const Finding& a, const Finding& b) { return a.level < b.level; });
    return out;
}

} // namespace resource_manager
