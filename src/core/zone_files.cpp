#include "zone_files.h"
#include "model_animations.h"

#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/lvl/lvl_reader.h"

#include <QDateTime>
#include <QFileInfo>
#include <algorithm>
#include <map>
#include <set>

namespace resource_manager {

// The object that makes others; its config says which
static constexpr uint32_t kSpawner = 176;

static qint64 age(const QString& path) { return QFileInfo(path).lastModified().toMSecsSinceEpoch(); }

bool ZoneFile::still_so() const {
    return std::all_of(read.begin(), read.end(), [](const auto& f) { return QFileInfo::exists(f.first) && age(f.first) == f.second; });
}

std::vector<std::pair<qlonglong, QString>> zones_with_files(DbManager& db, const QString& res) {
    std::vector<std::pair<qlonglong, QString>> out;
    if (!db.is_open() || res.isEmpty() || !db.has_table("ZoneTable")) return out;
    db.query("SELECT zoneID, zoneName FROM ZoneTable WHERE zoneName LIKE '%.luz' ORDER BY zoneID;", [&](sqlite3_stmt* s) {
        const QString path = nif_viewer::foundFile(res, "maps/" + db.text(s, 1).trimmed());
        if (QFileInfo(path).isFile()) out.emplace_back(sqlite3_column_int64(s, 0), path);
    });
    return out;
}

std::optional<ZoneFile> read_zone(const QString& res, const QString& zone_name, QString* why) {
    auto no = [&](const QString& text) {
        if (why) *why = text;
        return std::nullopt;
    };
    if (zone_name.trimmed().isEmpty()) return no("The zone has no file.");
    if (res.isEmpty()) return no("The client's res folder is not known: choose it in the Preview tab of an object.");
    ZoneFile zone;
    zone.path = nif_viewer::foundFile(res, "maps/" + zone_name.trimmed());
    if (!QFileInfo(zone.path).isFile()) return no(QString("%1 is not among the client's files.").arg(zone_name));
    lu::assets::LuzFile luz;
    try {
        luz = lu::assets::luz_parse(nif_viewer::bytesOf(zone.path));
    } catch (const std::exception& e) {
        return no(QString("%1 cannot be read: %2").arg(zone_name, QString::fromUtf8(e.what())));
    }
    const QString folder = QFileInfo(zone.path).absolutePath();
    zone.read.emplace_back(zone.path, age(zone.path));
    zone.scenes = static_cast<int>(luz.scenes.size());
    for (const auto& scene : luz.scenes) {
        const QString file = QString::fromStdString(scene.filename);
        const QString name = scene.name.empty() ? file : QString::fromStdString(scene.name);
        const QString path = nif_viewer::foundFile(folder, file);
        if (!QFileInfo(path).isFile()) {
            zone.problems << QString("%1 is not there").arg(file);
            continue;
        }
        zone.read.emplace_back(path, age(path));
        try {
            for (const auto& o : lu::assets::lvl_parse(nif_viewer::bytesOf(path)).objects) {
                Placement p{static_cast<qlonglong>(o.lot), Placement::Way::Placed, name, {}, 0, o.position.x, o.position.z, o.position.y, o.object_id, path};
                if (o.lot == kSpawner)
                    for (const auto& entry : o.config)
                        if (entry.key == "spawntemplate") {
                            const qlonglong lot = QString::fromStdString(entry.raw_value).toLongLong();
                            if (lot > 0) {
                                p.lot = lot;
                                p.way = Placement::Way::Spawner;
                            }
                        }
                zone.placements.push_back(std::move(p));
            }
        } catch (const std::exception& e) {
            zone.problems << QString("%1 cannot be read: %2").arg(file, QString::fromUtf8(e.what()));
        }
    }
    for (const auto& path : luz.paths) {
        if (path.path_type != lu::assets::LuzPathType::Spawner) continue;
        for (const auto& point : path.waypoints)
            zone.placements.push_back({static_cast<qlonglong>(path.spawner.spawned_lot), Placement::Way::Network, {}, QString::fromStdString(path.name),
                                       static_cast<int>(path.spawner.num_to_maintain), point.position.x, point.position.z, point.position.y, 0, {}});
    }
    return zone;
}

const std::vector<ZoneAtlas::Entry>& ZoneAtlas::zones(DbManager& db, const QString& res) {
    std::vector<std::pair<qlonglong, QString>> named;
    if (db.is_open() && db.has_table("ZoneTable"))
        db.query("SELECT zoneID, zoneName FROM ZoneTable WHERE zoneName LIKE '%.luz' ORDER BY zoneID;",
                 [&](sqlite3_stmt* s) { named.emplace_back(sqlite3_column_int64(s, 0), db.text(s, 1).trimmed()); });
    QString key = res;
    std::map<QString, QString> paths;
    for (const auto& [zone, name] : named) {
        const auto [at, added] = paths.try_emplace(name);
        if (added && !res.isEmpty()) at->second = nif_viewer::foundFile(res, "maps/" + name);
        key += QString("|%1=%2").arg(zone).arg(at->second.isEmpty() ? QString() : at->second + QFileInfo(at->second).lastModified().toString(Qt::ISODateWithMs));
    }
    if (key == key_ && std::all_of(zones_.begin(), zones_.end(), [](const Entry& e) { return e.file->still_so(); })) return zones_;
    zones_.clear();
    std::map<QString, std::shared_ptr<const ZoneFile>> files;
    for (const auto& [zone, name] : named) {
        if (paths.at(name).isEmpty()) continue;
        const auto [at, added] = files.try_emplace(paths.at(name));
        if (added)
            if (auto file = read_zone(res, name)) at->second = std::make_shared<const ZoneFile>(std::move(*file));
        if (at->second) zones_.push_back({zone, at->second});
    }
    key_ = key;
    return zones_;
}

std::vector<ZoneAtlas::Place> ZoneAtlas::places_of(DbManager& db, const QString& res, qlonglong lot) {
    std::vector<Place> out;
    for (const Entry& e : zones(db, res)) {
        Place place{e};
        for (const Placement& p : e.file->placements) {
            if (p.lot != lot) continue;
            ++(p.way == Placement::Way::Placed ? place.placed : p.way == Placement::Way::Spawner ? place.spawners : place.network_places);
        }
        if (place.placed + place.spawners + place.network_places) out.push_back(std::move(place));
    }
    return out;
}

std::vector<ZoneObject> objects_in(DbManager& db, Names& names, const ZoneFile& zone) {
    std::map<qlonglong, ZoneObject> all;
    std::set<std::pair<qlonglong, QString>> networks;
    for (const Placement& p : zone.placements) {
        ZoneObject& o = all[p.lot];
        o.lot = p.lot;
        if (p.way == Placement::Way::Placed) ++o.placed;
        if (p.way == Placement::Way::Spawner) ++o.spawners;
        if (p.way == Placement::Way::Network) {
            ++o.network_places;
            if (networks.emplace(p.lot, p.network).second) {
                ++o.networks;
                o.maintain += p.maintain;
            }
        }
    }
    // The table once, not once per object
    std::map<qlonglong, std::map<int, qlonglong>> components;
    db.query("SELECT id, component_type, component_id FROM ComponentsRegistry;", [&](sqlite3_stmt* s) {
        const qlonglong lot = sqlite3_column_int64(s, 0);
        if (all.contains(lot)) components[lot][sqlite3_column_int(s, 1)] = sqlite3_column_int64(s, 2);
    });
    std::set<qlonglong> known;
    db.query("SELECT id FROM Objects;", [&](sqlite3_stmt* s) { known.insert(sqlite3_column_int64(s, 0)); });

    static const char* const order[] = {"Not in the database", "Mission givers", "Shops", "Ways to other zones", "Activities", "Enemies", "Pets", "Collectibles",
                                        "Quick builds", "Can be smashed", "Bouncers", "Sounds", "Everything else"};
    auto one = [&](const std::string& table, const char* expression, qlonglong id) {
        if (!db.has_table(table)) return QVariant();
        try {
            return db.first(std::string("SELECT ") + expression + " FROM " + table + " WHERE id=? LIMIT 1;", {id});
        } catch (const DbError&) {  // a version without that column
            return QVariant();
        }
    };
    auto to_zone = [&](const QVariant& target) {
        const qlonglong id = target.toLongLong();
        return id > 0 ? QString("to %1").arg(names.name("ZoneTable", id)) : QString();
    };
    std::vector<ZoneObject> out;
    for (auto& [lot, o] : all) {
        const auto& has = components[lot];
        auto id = [&](int type) { const auto it = has.find(type); return it == has.end() ? qlonglong(-1) : it->second; };
        auto any = [&](std::initializer_list<int> types) { return std::any_of(types.begin(), types.end(), [&](int t) { return has.contains(t); }); };
        if (!known.contains(lot)) {
            o.kind = order[0];
        } else if (has.contains(73)) {
            o.kind = order[1];
            const int missions = one("MissionNPCComponent", "COUNT(DISTINCT missionID)", id(73)).toInt();
            o.about = missions == 1 ? QString("1 mission") : QString("%1 missions").arg(missions);
        } else if (any({16, 65, 100, 102})) {
            o.kind = order[2];
            o.about = has.contains(65) ? "properties" : has.contains(100) ? "takes donations" : has.contains(102) ? "for achievements" : "";
        } else if (any({43, 67, 97})) {
            o.kind = order[3];
            o.about = has.contains(67) ? to_zone(one("RocketLaunchpadControlComponent", "targetZone", id(67))) : QString();
            if (o.about.isEmpty() && has.contains(43)) o.about = to_zone(one("PropertyEntranceComponent", "mapID", id(43)));
            if (o.about.isEmpty() && has.contains(97)) o.about = "to several zones";
        } else if (any({19, 39, 71, 103})) {
            o.kind = order[4];
            for (int type : {19, 39, 71, 103})
                if (o.about.isEmpty() && id(type) > 0) o.about = names.name("Activities", id(type));
        } else if (has.contains(60)) {
            o.kind = order[5];
            const QVariant health = one("DestructibleComponent", "life", id(7)), level = one("DestructibleComponent", "level", id(7));
            if (health.isValid()) o.about = QString("%1 health").arg(health.toInt()) + (level.toInt() > 0 ? QString(", level %1").arg(level.toInt()) : "");
        } else if (has.contains(26)) {
            o.kind = order[6];
        } else if (has.contains(23)) {
            o.kind = order[7];
        } else if (has.contains(48)) {
            o.kind = order[8];
        } else if (has.contains(7)) {
            o.kind = order[9];
        } else if (has.contains(6)) {
            o.kind = order[10];
        } else if (any({54, 55, 56, 77, 79})) {
            o.kind = order[11];
        } else {
            o.kind = order[12];
        }
        out.push_back(std::move(o));
    }
    auto rank = [&](const ZoneObject& o) { return std::find_if(std::begin(order), std::end(order), [&](const char* k) { return o.kind == k; }) - std::begin(order); };
    std::stable_sort(out.begin(), out.end(), [&](const ZoneObject& a, const ZoneObject& b) { return rank(a) < rank(b); });
    return out;
}

} // namespace resource_manager
