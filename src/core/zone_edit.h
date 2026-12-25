#pragma once
// zone_edit.h — puts objects into the scenes (.lvl) of a zone, moves them and takes them out,
// and joins the changes of two mods to the same scene.

#include <QByteArray>
#include <QImage>
#include <QRectF>
#include <QString>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace lu::assets { struct TerrainFile; }

namespace resource_manager {

struct ScenePlace {
    quint64 id = 0;       // of the placed object, unique in its zone. 0: a new one
    qlonglong lot = 0;    // what stands there; with a spawner, what it makes
    bool spawner = false; // made by a spawner, so it comes back after it was smashed or taken
    double respawn = 20;  // seconds until then
    double x = 0, y = 0, z = 0;
    double turn = 0;      // degrees around the vertical axis
    double scale = 1;
};

struct Scene {
    int id = 0;       // as the terrain names it
    bool plain = true;  // false: it is one of the scenes for sounds or effects
    QString name;
    QString path;     // of the .lvl; empty: it is not there
    std::vector<ScenePlace> places;
};

QByteArray file_bytes(const QString& path);  // throws DbError

// All scenes of a zone with what stands there. Throws DbError.
std::vector<Scene> read_scenes(const QString& luz);

std::vector<ScenePlace> read_scene(const QByteArray& scene);

// The scene file with the place in it: a new one if it has no id yet (it gets one that is not in
// `taken`), else the one of that id, moved. Settings of an existing one stay as they are.
// Throws DbError.
QByteArray put_place(const QByteArray& scene, ScenePlace& place, const std::set<quint64>& taken);
QByteArray drop_place(const QByteArray& scene, quint64 id);
QByteArray without_spawners(const QByteArray& scene);

// What changed from `base` to `changed`, done to `onto`: objects by their number, everything else
// in the file as a whole. Files that cannot be read as scenes: `changed`.
QByteArray join_scenes(const QByteArray& base, const QByteArray& changed, const QByteArray& onto);

// The ground of a zone: how high it is, which scene a spot belongs to, and a picture from above.
class Ground {
public:
    static std::shared_ptr<const Ground> of(const QString& luz);  // null: it has no terrain that can be read
    ~Ground();
    std::optional<double> height(double x, double z) const;
    std::optional<int> scene(double x, double z) const;
    const QImage& picture() const { return picture_; }  // rows along z, columns along x, each from its lowest
    QRectF area() const { return area_; }               // what it covers

private:
    explicit Ground(std::unique_ptr<lu::assets::TerrainFile> file);
    std::unique_ptr<lu::assets::TerrainFile> file_;
    QImage picture_;
    QRectF area_;
};

} // namespace resource_manager
