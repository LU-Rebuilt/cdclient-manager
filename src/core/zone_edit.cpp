#include "zone_edit.h"
#include "db_manager.h"
#include "model_animations.h"

#include "netdevil/common/ldf/ldf_reader.h"
#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/zone/lvl/lvl_writer.h"
#include "netdevil/zone/terrain/terrain_reader.h"

#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace resource_manager {

using lu::assets::LvlFile;
using lu::assets::LvlObject;

static constexpr uint32_t kSpawner = 176;

static LvlFile parsed(const QByteArray& bytes) {
    try {
        return lu::assets::lvl_parse({reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())});
    } catch (const std::exception& e) {
        throw DbError(std::string("The scene cannot be read: ") + e.what());
    }
}

static QByteArray written(const LvlFile& file) {
    try {
        const auto bytes = lu::assets::lvl_write(file);
        return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
    } catch (const std::exception& e) {
        throw DbError(std::string("The scene cannot be written: ") + e.what());
    }
}

static const lu::assets::LdfEntry* setting(const LvlObject& o, const char* key) {
    const lu::assets::LdfEntry* found = nullptr;  // the game keeps the last one of a name
    for (const auto& e : o.config) if (e.key == key) found = &e;
    return found;
}

QByteArray file_bytes(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) throw DbError("Could not read " + path.toStdString() + ": " + f.errorString().toStdString());
    return f.readAll();
}

static ScenePlace place_of(const LvlObject& o) {
    ScenePlace p;
    p.id = o.object_id;
    p.lot = o.lot;
    p.x = o.position.x;
    p.y = o.position.y;
    p.z = o.position.z;
    p.scale = o.scale;
    // The heading: where the object's own forward axis (z) points, seen from above
    const auto& q = o.rotation;
    p.turn = std::atan2(2.0 * (q.x * q.z + q.w * q.y), 1.0 - 2.0 * (q.x * q.x + q.y * q.y)) * 180.0 / std::numbers::pi;
    if (o.lot == kSpawner)
        if (const auto* made = setting(o, "spawntemplate"))
            if (const qlonglong lot = QString::fromStdString(made->raw_value).toLongLong(); lot > 0) {
                p.lot = lot;
                p.spawner = true;
                if (const auto* again = setting(o, "respawn")) {
                    p.respawn = QString::fromStdString(again->raw_value).toDouble();
                    if (again->type_id == 5) p.respawn /= 1000;  // whole numbers are milliseconds
                }
            }
    return p;
}

std::vector<Scene> read_scenes(const QString& luz) {
    lu::assets::LuzFile zone;
    try {
        zone = lu::assets::luz_parse(nif_viewer::bytesOf(luz));
    } catch (const std::exception& e) {
        throw DbError(QFileInfo(luz).fileName().toStdString() + " cannot be read: " + e.what());
    }
    std::vector<Scene> out;
    for (const auto& s : zone.scenes) {
        const QString file = QString::fromStdString(s.filename);
        Scene scene{static_cast<int>(s.id), s.type == 0, s.name.empty() ? file : QString::fromStdString(s.name), nif_viewer::foundFile(QFileInfo(luz).absolutePath(), file), {}};
        if (!QFileInfo(scene.path).isFile()) scene.path.clear();
        if (!scene.path.isEmpty())
            try {
                for (const auto& o : lu::assets::lvl_parse(nif_viewer::bytesOf(scene.path)).objects) scene.places.push_back(place_of(o));
            } catch (const std::exception&) {
                scene.path.clear();
            }
        out.push_back(std::move(scene));
    }
    return out;
}

std::vector<ScenePlace> read_scene(const QByteArray& scene) {
    std::vector<ScenePlace> out;
    for (const auto& o : parsed(scene).objects) out.push_back(place_of(o));
    return out;
}

static void turn(LvlObject& o, double degrees) {
    const double half = degrees * std::numbers::pi / 360;
    o.rotation = {0, static_cast<float>(std::sin(half)), 0, static_cast<float>(std::cos(half))};
}

static std::string number(double v) { return QString::number(v, 'g', 7).toStdString(); }

QByteArray put_place(const QByteArray& scene, ScenePlace& p, const std::set<quint64>& taken) {
    LvlFile file = parsed(scene);
    if (file.objects_truncated) throw DbError("The scene file ends in the middle of an object, so nothing can be added.");
    for (double v : {p.x, p.y, p.z, p.turn, p.scale, p.respawn})
        if (!std::isfinite(v)) throw DbError("The place has a number that is none.");
    LvlObject* o = nullptr;
    if (p.id) {
        for (auto& other : file.objects) if (other.object_id == p.id) o = &other;
        if (!o) throw DbError("The object is no longer in the scene.");
        const ScenePlace was = place_of(*o);
        if (std::abs(was.turn - p.turn) > 0.005) turn(*o, p.turn);  // else it may lean, and stays so
        if (was.spawner && p.spawner && std::abs(was.respawn - p.respawn) > 1e-6)
            for (auto& e : o->config)
                if (e.key == "respawn") {
                    e.raw_value = e.type_id == 5 ? QString::number(std::llround(p.respawn * 1000)).toStdString() : number(p.respawn);
                    e.value = lu::assets::ldf_parse_value(e.type, e.raw_value);
                }
    } else {
        std::set<quint64> all = taken;
        for (const auto& other : file.objects) all.insert(other.object_id);
        // As long as those of the game's own zones; by chance, so that two mods do not take the same
        do p.id = (quint64(1) << 42) + QRandomGenerator::global()->generate64() % (quint64(1) << 42); while (all.contains(p.id));
        o = &file.objects.emplace_back();
        o->object_id = p.id;
        o->lot = p.spawner ? kSpawner : static_cast<uint32_t>(p.lot);
        o->node_type = lu::assets::LvlNodeType::Building;
        o->glom_id = 1;
        turn(*o, p.turn);
        // What every object in the game's own zones has, with the value that most of them have
        std::string text = "CheckPrecondition=0:\nadd_to_navmesh=7:1\nbounding_radius_override=3:0\ncamGradSnap=7:0\ncamPrefersToFadeObject=7:1\ncarver_only=7:0\ncreate_physics=7:1\n"
                           "custom_config_names=0:\nfriction=3:1.5\nfxpriority=1:0\nignoreCameraCollision=7:0\ninteraction_distance=3:16\nis_smashable=7:0\nloadOnClientOnly=7:0\nloadSrvrOnly=7:0\n";
        if (p.spawner) text += "max_to_spawn=1:-1\n";
        text += "navmesh_carver=7:0\n";
        if (p.spawner) text += "no_auto_spawn=7:1\nno_timed_spawn=7:1\nradius=3:0\n";
        text += "renderCullingGroup=5:0\n";
        if (p.spawner) text += "respawn=3:" + number(p.respawn) + "\n";
        text += "sceneIDOverride=1:255\nsceneIDOverrideEnabled=7:0\nsceneLayerIDOverride=5:0\n";
        if (p.spawner) text += "spawner_active_on_load=7:1\nspawntemplate=1:" + std::to_string(p.lot) + "\n";
        text += "template=1:-1";
        o->config_text = text;
        o->config = lu::assets::ldf_parse_name_value(text);
        file.has_objects = true;
    }
    o->position = {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
    o->scale = static_cast<float>(p.scale);
    return written(file);
}

QByteArray drop_place(const QByteArray& scene, quint64 id) {
    LvlFile file = parsed(scene);
    if (!std::erase_if(file.objects, [&](const LvlObject& o) { return o.object_id == id; })) throw DbError("The object is no longer in the scene.");
    return written(file);
}

QByteArray without_spawners(const QByteArray& scene) {
    LvlFile file = parsed(scene);
    return std::erase_if(file.objects, [](const LvlObject& o) { return o.lot == kSpawner; }) ? written(file) : scene;
}

static bool same(const LvlObject& a, const LvlObject& b) {
    LvlFile one, two;
    one.version = two.version = 46;
    one.objects = {a};
    two.objects = {b};
    return lu::assets::lvl_write(one) == lu::assets::lvl_write(two);
}

// All of the file but its objects
static QByteArray rest(LvlFile file) {
    file.objects.clear();
    return written(file);
}

QByteArray join_scenes(const QByteArray& base, const QByteArray& changed, const QByteArray& onto) {
    if (base == onto || changed == onto) return changed;
    if (base == changed) return onto;
    try {
        const LvlFile was = parsed(base), now = parsed(changed);
        LvlFile out = parsed(onto);
        if (now.old_format != out.old_format || now.version != out.version) return changed;
        if (rest(was) != rest(now)) {
            auto objects = std::move(out.objects);
            out = now;
            out.objects = std::move(objects);
        }
        std::map<quint64, const LvlObject*> before, after;
        for (const auto& o : was.objects) before[o.object_id] = &o;
        for (const auto& o : now.objects) after[o.object_id] = &o;
        std::set<quint64> there;
        std::erase_if(out.objects, [&](const LvlObject& o) { return before.contains(o.object_id) && !after.contains(o.object_id); });
        for (auto& o : out.objects) {
            there.insert(o.object_id);
            const auto a = after.find(o.object_id);
            if (a == after.end()) continue;
            const auto b = before.find(o.object_id);
            if (b == before.end() || !same(*a->second, *b->second)) o = *a->second;
        }
        for (const auto& o : now.objects) {
            if (there.contains(o.object_id)) continue;
            const auto b = before.find(o.object_id);
            // Somebody else took it out, and here nothing was done to it
            if (b != before.end() && same(o, *b->second)) continue;
            out.objects.push_back(o);
        }
        out.has_objects = out.has_objects || !out.objects.empty();
        return written(out);
    } catch (const std::exception&) {
        return changed;
    }
}

// ── Ground ──────────────────────────────────────────────────────────────────

Ground::~Ground() = default;

std::shared_ptr<const Ground> Ground::of(const QString& luz) {
    try {
        const auto zone = lu::assets::luz_parse(nif_viewer::bytesOf(luz));
        const QString raw = nif_viewer::foundFile(QFileInfo(luz).absolutePath(), QString::fromStdString(zone.raw_path));
        if (zone.raw_path.empty() || !QFileInfo(raw).isFile()) return nullptr;
        auto file = std::make_unique<lu::assets::TerrainFile>(lu::assets::terrain_parse(nif_viewer::bytesOf(raw)));
        std::erase_if(file->chunks, [](const auto& c) { return c.width < 2 || c.height < 2 || c.scale <= 0 || c.heightmap.size() < size_t(c.width) * c.height; });
        if (file->chunks.empty()) return nullptr;
        return std::shared_ptr<const Ground>(new Ground(std::move(file)));
    } catch (const std::exception&) {
        return nullptr;
    }
}

// Rows of a chunk go along x, its columns along z
static const lu::assets::TerrainChunk* chunk_at(const lu::assets::TerrainFile& file, double x, double z, double& row, double& col) {
    for (const auto& c : file.chunks) {
        row = (x - c.offset_x) / c.scale;
        col = (z - c.offset_z) / c.scale;
        if (row >= 0 && col >= 0 && row <= c.height - 1 && col <= c.width - 1) return &c;
    }
    return nullptr;
}

std::optional<double> Ground::height(double x, double z) const {
    double row = 0, col = 0;
    const auto* c = chunk_at(*file_, x, z, row, col);
    if (!c) return {};
    const auto r = std::min(static_cast<uint32_t>(row), c->height - 2), k = std::min(static_cast<uint32_t>(col), c->width - 2);
    const double a = row - r, b = col - k;
    auto h = [&](uint32_t i, uint32_t j) { return static_cast<double>(c->heightmap[size_t(i) * c->width + j]); };
    return h(r, k) * (1 - a) * (1 - b) + h(r + 1, k) * a * (1 - b) + h(r, k + 1) * (1 - a) * b + h(r + 1, k + 1) * a * b;
}

std::optional<int> Ground::scene(double x, double z) const {
    double row = 0, col = 0;
    const auto* c = chunk_at(*file_, x, z, row, col);
    const uint32_t n = c ? c->color_map_res : 0;
    if (!n || c->scene_map.size() < size_t(n) * n) return {};
    const auto r = std::min(static_cast<uint32_t>(row / (c->height - 1) * n), n - 1), k = std::min(static_cast<uint32_t>(col / (c->width - 1) * n), n - 1);
    return c->scene_map[size_t(r) * n + k];
}

Ground::Ground(std::unique_ptr<lu::assets::TerrainFile> file) : file_(std::move(file)) {
    double step = 1e9;
    for (const auto& c : file_->chunks) {
        const QRectF r(c.offset_x, c.offset_z, (c.height - 1) * c.scale, (c.width - 1) * c.scale);
        area_ = area_.isNull() ? r : area_.united(r);
        step = std::min(step, static_cast<double>(c.scale));
    }
    step = std::max(step, std::max(area_.width(), area_.height()) / 1600);
    picture_ = QImage(std::max(1, static_cast<int>(area_.width() / step)), std::max(1, static_cast<int>(area_.height() / step)), QImage::Format_ARGB32);
    picture_.fill(Qt::transparent);
    // The colors in the file are light and shadow, not what the ground looks like; so: by height
    std::vector<float> heights;
    for (const auto& c : file_->chunks)
        for (size_t i = 0; i < c.heightmap.size(); i += 7) if (std::isfinite(c.heightmap[i])) heights.push_back(c.heightmap[i]);
    std::sort(heights.begin(), heights.end());
    const float low = heights.empty() ? 0 : heights[heights.size() / 50], high = heights.empty() ? 0 : heights[heights.size() - 1 - heights.size() / 50];
    for (const auto& c : file_->chunks) {
        const int left = static_cast<int>((c.offset_x - area_.left()) / step), top = static_cast<int>((c.offset_z - area_.top()) / step);
        const int right = std::min(picture_.width(), static_cast<int>(std::ceil((c.offset_x + (c.height - 1) * c.scale - area_.left()) / step)));
        const int bottom = std::min(picture_.height(), static_cast<int>(std::ceil((c.offset_z + (c.width - 1) * c.scale - area_.top()) / step)));
        for (int py = std::max(0, top); py < bottom; ++py) {
            auto* line = reinterpret_cast<QRgb*>(picture_.scanLine(py));
            for (int px = std::max(0, left); px < right; ++px) {
                const double row = std::clamp(((px + 0.5) * step + area_.left() - c.offset_x) / c.scale, 0.0, c.height - 1.0);
                const double col = std::clamp(((py + 0.5) * step + area_.top() - c.offset_z) / c.scale, 0.0, c.width - 1.0);
                const auto r = std::min(static_cast<uint32_t>(row), c.height - 2), k = std::min(static_cast<uint32_t>(col), c.width - 2);
                const float here = c.heightmap[size_t(r) * c.width + k];
                const float dx = (c.heightmap[size_t(r + 1) * c.width + k] - here) / c.scale, dz = (c.heightmap[size_t(r) * c.width + k + 1] - here) / c.scale;
                // Light from the upper left of the map, where x and z are highest
                const float light = std::clamp((1 - 0.6f * dx - 0.6f * dz) / std::sqrt(1 + dx * dx + dz * dz), 0.25f, 1.5f);
                const float up = std::clamp((here - low) / std::max(high - low, 1.0f), 0.0f, 1.0f);
                auto mix = [&](float deep, float top) { return std::clamp(static_cast<int>((deep + (top - deep) * up) * light), 0, 255); };
                line[px] = qRgb(mix(70, 205), mix(95, 200), mix(105, 180));
            }
        }
    }
}

} // namespace resource_manager
