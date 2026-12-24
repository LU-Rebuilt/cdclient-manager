#pragma once
// zone_files.h — what stands in a zone, from the client's own files (.luz with its .lvl scenes),
// and what each of those objects is for, from the database.

#include "relations.h"

#include <QStringList>
#include <memory>
#include <optional>

namespace resource_manager {

struct Placement {
    enum class Way { Placed, Spawner, Network };
    qlonglong lot = 0;
    Way way = Way::Placed;
    QString scene;    // empty for a network, which belongs to the whole zone
    QString network;  // its name
    int maintain = 0; // networks: how many there are at a time
    double x = 0, z = 0;
    double y = 0;
    qulonglong id = 0;  // of the placed object; 0 for a network
    QString file;       // the .lvl it is in
};

struct ZoneFile {
    QString path;
    int scenes = 0;
    std::vector<Placement> placements;  // a network has one for every place it can use
    QStringList problems;               // scenes that are not there or cannot be read
    std::vector<std::pair<QString, qint64>> read;  // the files, and how old they were
    bool still_so() const;              // none of them changed since
};
// The file of every zone in the database that has one: number of the zone and path.
std::vector<std::pair<qlonglong, QString>> zones_with_files(DbManager& db, const QString& res);
// zone_name: ZoneTable.zoneName, a path from res/maps. Empty: the file is not there or broken,
// and `why` says so.
std::optional<ZoneFile> read_zone(const QString& res, const QString& zone_name, QString* why = nullptr);

// Every zone of the database whose file the client has. Reading them takes a moment, so they are
// kept until the database names other files or one of them changes.
class ZoneAtlas {
public:
    struct Entry {
        qlonglong zone = 0;
        std::shared_ptr<const ZoneFile> file;  // zones can share one
    };
    const std::vector<Entry>& zones(DbManager& db, const QString& res);
    // The zones where an object is, by number, and how often it is there in each way.
    struct Place { Entry entry; int placed = 0, spawners = 0, network_places = 0; };
    std::vector<Place> places_of(DbManager& db, const QString& res, qlonglong lot);

private:
    QString key_;
    std::vector<Entry> zones_;
};

// One kind of object in a zone.
struct ZoneObject {
    qlonglong lot = 0;
    int placed = 0, spawners = 0, network_places = 0;
    int networks = 0, maintain = 0;  // how many the networks keep there together
    QString kind;   // the group it is shown in: "Mission givers", "Shops", ...
    QString about;  // "3 missions", "to Nimbus Station", ...
};
// By kind, the ones players care about most first; within a kind by number.
std::vector<ZoneObject> objects_in(DbManager& db, Names& names, const ZoneFile& zone);

} // namespace resource_manager
