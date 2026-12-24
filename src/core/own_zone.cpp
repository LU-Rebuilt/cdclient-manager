#include "own_zone.h"
#include "goods.h"
#include "model_animations.h"
#include "zone_edit.h"

#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/luz/luz_writer.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <algorithm>
#include <set>

namespace resource_manager {

qlonglong free_zone_number(DbManager& db) {
    std::set<qlonglong> used;
    db.query("SELECT zoneID FROM ZoneTable;", [&](sqlite3_stmt* s) { used.insert(sqlite3_column_int64(s, 0)); });
    // Above all of the game's own, by chance, so that two mods seldom take the same
    std::vector<qlonglong> free;
    for (qlonglong n = 59000; n <= kLastZone; ++n) if (!used.contains(n)) free.push_back(n);
    if (free.empty()) for (qlonglong n = 1; n <= kLastZone; ++n) if (!used.contains(n)) free.push_back(n);
    if (free.empty()) throw DbError("There is no free zone number.");
    return free[QRandomGenerator::global()->bounded(static_cast<quint32>(free.size()))];
}

QString folder_name(const QString& name) {
    QString out = name.normalized(QString::NormalizationForm_KD).toLower();
    out.remove(QRegularExpression("[^a-z0-9 _-]"));
    out = out.trimmed().replace(QRegularExpression("[ -]+"), "_");
    return out.left(40);
}

static lu::assets::LuzFile read_luz(const QString& path) {
    try {
        return lu::assets::luz_parse(nif_viewer::bytesOf(path));
    } catch (const std::exception& e) {
        throw DbError(QFileInfo(path).fileName().toStdString() + " cannot be read: " + e.what());
    }
}

std::vector<std::pair<QString, QString>> files_of_zone(const QString& res, const QString& zone_name, qlonglong from, const OwnZone& to) {
    const QString luz = nif_viewer::foundFile(res, "maps/" + zone_name.trimmed());
    if (!QFileInfo(luz).isFile()) throw DbError("The files of this zone are not in the client's folder.");
    const auto zone = read_luz(luz);
    const QDir folder = QFileInfo(luz).dir();
    const QString goes = "res/maps/mods/" + to.folder + "/";
    std::vector<std::pair<QString, QString>> out;
    std::set<QString> stems, seen;
    auto add = [&](const QString& file, const QString& place) { if (seen.insert(QFileInfo(file).absoluteFilePath()).second) out.emplace_back(file, place); };
    auto part = [&](const std::string& name) {
        const QString relative = QDir::cleanPath(QString::fromStdString(name).replace('\\', '/'));
        const QString file = nif_viewer::foundFile(folder.path(), relative);
        if (name.empty() || !QFileInfo(file).isFile()) return;
        if (relative.startsWith("..") || QDir::isAbsolutePath(relative)) throw DbError("This zone uses " + name + " of another folder, so it cannot be copied as a whole.");
        stems.insert(QFileInfo(relative).completeBaseName().toLower());
        add(file, goes + folder.relativeFilePath(file));
    };
    add(luz, goes + QFileInfo(luz).fileName());
    stems.insert(QFileInfo(luz).completeBaseName().toLower());
    part(zone.raw_path);
    for (const auto& s : zone.scenes) part(s.filename);
    // Triggers, sounds and the rest have the name of the zone or of a scene. The parts keep their names,
    // so all of them, and the small map, are found as before
    for (const QFileInfo& f : folder.entryInfoList(QDir::Files))
        if (f.suffix().compare("luz", Qt::CaseInsensitive) != 0 && stems.contains(f.completeBaseName().toLower())) add(f.filePath(), goes + f.fileName());
    // Pictures the game finds by the zone's number
    const QString sign = nif_viewer::foundFile(res, QString("textures/ui/signage/%1.dds").arg(from));
    if (QFileInfo(sign).isFile()) out.emplace_back(sign, QString("res/textures/ui/signage/%1.dds").arg(to.number));
    return out;
}

void make_zone(Batch& b, const QString& res, const OwnZone& zone) {
    if (zone.number <= 0 || zone.number > kLastZone) throw DbError("A zone's number goes from 1 to 65535.");
    if (zone.name.trimmed().isEmpty() || zone.folder.isEmpty() || folder_name(zone.folder) != zone.folder) throw DbError("The zone needs a name, and a folder in small letters without spaces.");
    if (b.db.first("SELECT 1 FROM ZoneTable WHERE zoneID=?;", {zone.number}).isValid()) throw DbError("Zone " + std::to_string(zone.number) + " is there already.");
    const QVariant row = b.db.first("SELECT rowid FROM ZoneTable WHERE zoneID=? LIMIT 1;", {zone.from});
    if (!row.isValid()) throw DbError("The zone to copy is not there.");
    if (!nif_viewer::foundFile(res, "maps/mods/" + zone.folder).isEmpty() || QFileInfo::exists(res + "/maps/mods/" + zone.folder)) throw DbError("There is a folder maps/mods/" + zone.folder.toStdString() + " already.");

    const QString old_name = b.db.first("SELECT zoneName FROM ZoneTable WHERE zoneID=? LIMIT 1;", {zone.from}).toString();
    const auto files = files_of_zone(res, old_name, zone.from, zone);
    for (const auto& [file, place] : files) {
        QByteArray bytes = file_bytes(file);
        if (place.endsWith(".luz", Qt::CaseInsensitive)) {
            auto luz = read_luz(file);
            luz.world_id = static_cast<uint32_t>(zone.number);
            if (zone.without_life) std::erase_if(luz.paths, [](const auto& p) { return p.path_type == lu::assets::LuzPathType::Spawner; });
            const auto out = lu::assets::luz_write(luz);
            bytes = QByteArray(reinterpret_cast<const char*>(out.data()), static_cast<qsizetype>(out.size()));
        } else if (zone.without_life && place.endsWith(".lvl", Qt::CaseInsensitive)) {
            bytes = without_spawners(bytes);
        }
        b.put_file(place, bytes);
    }

    const auto columns = b.db.column_names("ZoneTable");
    RowValues with{{"zoneID", zone.number}, {"zoneName", "mods/" + zone.folder + "/" + QFileInfo(files.front().second).fileName()}};
    if (std::find(columns.begin(), columns.end(), "DisplayDescription") != columns.end()) with.emplace_back("DisplayDescription", zone.name.trimmed());
    b.duplicate("ZoneTable", row.toLongLong(), with);
    b.copy_texts("ZoneTable", zone.from, zone.number);
    if (b.locale && b.locale->is_loaded())
        for (const QString& language : b.locale->languages()) b.set_text(QString("ZoneTable_%1_DisplayDescription").arg(zone.number), language, zone.name.trimmed());
    if (b.db.has_table("ZoneLoadingTips")) {
        std::vector<std::pair<int64_t, qlonglong>> tips;
        b.db.query("SELECT rowid, id FROM ZoneLoadingTips WHERE zoneid=?;", [&](sqlite3_stmt* s) { tips.emplace_back(sqlite3_column_int64(s, 0), sqlite3_column_int64(s, 1)); }, {zone.from});
        for (const auto& [rowid, id] : tips) {
            const qlonglong number = b.db.first("SELECT MAX(id) + 1 FROM ZoneLoadingTips;").toLongLong();
            b.duplicate("ZoneLoadingTips", rowid, {{"id", number}, {"zoneid", zone.number}});
            b.copy_texts("ZoneLoadingTips", id, number);
        }
    }
}

} // namespace resource_manager
