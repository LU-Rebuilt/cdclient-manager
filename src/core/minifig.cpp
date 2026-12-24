#include "minifig.h"
#include "client_files.h"

#include "model_animations.h"
#include "movie_view.h"
#include "nif_gl_widget.h"

#include <QPainter>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace resource_manager {

namespace {

// "\textures\minifig\MinifigTorsos\Torsos_1.swf" is there as torsos_1.gfx.
QString decal_file(DbManager& db, const QString& res, const char* table, int id) {
    try {
        QString path = db.first(std::string("SELECT High_path FROM ") + table + " WHERE ID=? LIMIT 1;", {id}).toString();
        if (path.endsWith(".swf", Qt::CaseInsensitive)) path = path.left(path.size() - 4) + ".gfx";
        return client_file(res, path);
    } catch (const DbError&) {
        return {};
    }
}

constexpr int kSkin = 2;  // of BrickColors: Bright yellow

QVariant given(const QVariant& v) { return v.isValid() && v.toInt() >= 0 && v.toInt() < 0x7ffd ? v : QVariant(); }  // above: changing colors

struct Item {
    qlonglong lot;
    QString slot, model;
    int shader = 0;  // mapShaders.id
    QVariant color, decal, place;  // color and decal: none if NULL or -1
};

std::vector<Item> items_of(DbManager& db, const std::vector<qlonglong>& lots) {
    std::vector<Item> out;
    for (qlonglong lot : lots)
        try {
            db.query("SELECT i.equipLocation, r.render_asset, i.color1, i.decal, i.offsetGroupID, r.shader_id FROM ComponentsRegistry c"
                     " JOIN ItemComponent i ON i.id=c.component_id LEFT JOIN ComponentsRegistry k ON k.id=c.id AND +k.component_type=2"
                     " LEFT JOIN RenderComponent r ON r.id=k.component_id WHERE c.id=? AND +c.component_type=11 LIMIT 1;",
                     [&](sqlite3_stmt* s) {
                         out.push_back({lot, db.text(s, 0), db.text(s, 1), sqlite3_column_int(s, 5), given(db.value(s, 2)), given(db.value(s, 3)), db.value(s, 4)});
                     }, {lot});
        } catch (const DbError&) {}
    return out;
}

// AccessoryDefaultLoc: where an item of this group sits on its bone. Column by column.
std::array<float, 16> place_of(DbManager& db, const QVariant& group) {
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (!group.isValid()) return m;
    try {
        db.query("SELECT Pos_X, Pos_Y, Pos_Z, Rot_X, Rot_Y, Rot_Z FROM AccessoryDefaultLoc WHERE GroupID=? LIMIT 1;", [&](sqlite3_stmt* s) {
            double a[3], sine[3], cosine[3];
            for (int i = 0; i < 3; ++i) {
                m[static_cast<size_t>(12 + i)] = static_cast<float>(sqlite3_column_double(s, i));
                a[i] = sqlite3_column_double(s, 3 + i) * std::numbers::pi / 180;
                sine[i] = std::sin(a[i]);
                cosine[i] = std::cos(a[i]);
            }
            // The client turns by Rot_X about X, but by -Rot_Z about Y and -Rot_Y about Z: v' = X * Y * Z * v
            std::swap(sine[1], sine[2]);
            std::swap(cosine[1], cosine[2]);
            sine[1] = -sine[1];
            sine[2] = -sine[2];
            const double r[3][3] = {
                {cosine[1] * cosine[2], -cosine[1] * sine[2], sine[1]},
                {cosine[0] * sine[2] + sine[0] * sine[1] * cosine[2], cosine[0] * cosine[2] - sine[0] * sine[1] * sine[2], -sine[0] * cosine[1]},
                {sine[0] * sine[2] - cosine[0] * sine[1] * cosine[2], sine[0] * cosine[2] + cosine[0] * sine[1] * sine[2], cosine[0] * cosine[1]}};
            for (size_t row = 0; row < 3; ++row)
                for (size_t c = 0; c < 3; ++c) m[c * 4 + row] = static_cast<float>(r[row][c]);
        }, {group});
    } catch (const DbError&) {}
    return m;
}

} // namespace

bool copy_looks(DbManager& db, qlonglong object, MinifigLook& look) {
    bool found = false;
    db.query("SELECT m.chest, m.legs, m.hairstyle, m.haircolor, m.chestdecal, m.eyebrowstyle, m.eyesstyle, m.mouthstyle FROM MinifigComponent m"
             " JOIN ComponentsRegistry c ON c.component_id=m.id AND c.component_type=35 WHERE c.id=? LIMIT 1;",
             [&](sqlite3_stmt* s) {
                 int c = 0;
                 for (int* to : {&look.chest, &look.legs, &look.hairstyle, &look.haircolor, &look.chestdecal, &look.eyebrows, &look.eyes, &look.mouth})
                     *to = sqlite3_column_int(s, c++);
                 found = true;
             }, {object});
    if (!found) return false;
    look.wears.clear();
    db.query("SELECT i.itemid FROM InventoryComponent i JOIN ComponentsRegistry c ON c.component_id=i.id AND c.component_type=17"
             " WHERE c.id=? AND i.equip<>0 ORDER BY i.rowid;",
             [&](sqlite3_stmt* s) { look.wears.push_back(sqlite3_column_int64(s, 0)); }, {object});
    return true;
}

QColor brick_color(DbManager& db, int id) {
    QColor out(163, 162, 164);  // a number that is not there: gray
    try {
        db.query("SELECT red, green, blue FROM BrickColors WHERE id=? LIMIT 1;", [&](sqlite3_stmt* s) {
            auto part = [&](int c) { return static_cast<float>(qBound(0.0, sqlite3_column_double(s, c), 1.0)); };
            out = QColor::fromRgbF(part(0), part(1), part(2));
        }, {id});
    } catch (const DbError&) {}
    return out;
}

std::optional<QColor> item_color(DbManager& db, qlonglong item) {
    const auto items = items_of(db, {item});
    if (items.empty() || !items[0].color.isValid()) return {};
    return brick_color(db, items[0].color.toInt());
}

QImage minifig_texture(DbManager& db, const QString& res, const MinifigLook& look) {
    MinifigLook now = look;
    int leg_print = -1;
    for (const Item& i : items_of(db, look.wears)) {
        if (i.slot == "chest") {
            if (i.color.isValid()) now.chest = i.color.toInt();
            if (i.decal.isValid()) now.chestdecal = i.decal.toInt();
        } else if (i.slot == "legs") {
            if (i.color.isValid()) now.legs = i.color.toInt();
            if (i.decal.isValid()) leg_print = i.decal.toInt();
        }
    }

    // What the scripts of torsos.gfx do. Without a print there is still the plain shirt of another.
    // The skin in a shirt's own movie is only for its artist: the game colors that of torsos.gfx.
    gfx_editor::StillMovie body(client_file(res, "textures/minifig/torsos.gfx"));
    if (!body.load_into("TorsoBindPoint_Game", decal_file(db, res, "MinifigDecals_Torsos", now.chestdecal)))
        body.load_into("TorsoBindPoint_Game", decal_file(db, res, "MinifigDecals_Torsos", 1));
    for (const char* part : {"Base", "Top"}) body.set_color(QString("TorsoBindPoint_Game/Torso/") + part, brick_color(db, now.chest));
    body.set_color("TorsoBindPoint_Game/Legs", brick_color(db, now.legs));
    body.remove("TorsoBindPoint_Game/SkinColor");
    body.set_color("SkinColor", brick_color(db, kSkin));
    if (leg_print >= 0) body.load_into("LegsBindPoint_Game", decal_file(db, res, "MinifigDecals_Legs", leg_print));
    QImage out = body.picture({512, 512});

    gfx_editor::StillMovie face(client_file(res, "textures/minifig/faces.gfx"));
    face.load_into("AllFaces/EyebrowsBind", decal_file(db, res, "MinifigDecals_Eyebrows", now.eyebrows));
    face.load_into("AllFaces/EyesBind", decal_file(db, res, "MinifigDecals_Eyes", now.eyes));
    face.load_into("AllFaces/MouthBind", decal_file(db, res, "MinifigDecals_Mouths", now.mouth));
    face.set_color("Skin", brick_color(db, kSkin));
    if (face.is_open()) {
        QPainter p(&out);
        p.drawImage(0, 0, face.picture({256, 128}));  // the head's part of the body's texture
    }
    return out;
}

QStringList dress_minifig(nif_viewer::NifGLWidget& view, DbManager& db, const QString& res, const MinifigLook& look) {
    QStringList missing;
    view.paint(minifig_texture(db, res, look));
    bool hat = false;
    for (const Item& i : items_of(db, look.wears)) {
        if (i.slot == "chest" || i.slot == "legs") continue;  // painted on
        hat |= i.slot == "hair";
        QString file = client_file(res, i.model), nif = file;
        try {
            if (file.endsWith(".kfm", Qt::CaseInsensitive)) nif_viewer::animationsIn(file, &nif);
        } catch (const std::exception&) {
            nif.clear();
        }
        if (i.slot.isEmpty() || nif.isEmpty() || !view.attach(nif_viewer::bytesOf(nif), nif, i.slot.toStdString(), place_of(db, i.place),
                                                           i.color.isValid() ? std::optional(brick_color(db, i.color.toInt())) : std::nullopt, i.shader))
            missing << QString("item %1").arg(i.lot);
    }
    if (look.hairstyle >= 1 && look.hairstyle <= 10 && !hat) {  // a hat hides the hair; the client has no others
        const QString nif = client_file(res, QString("mesh/character_create/cc_hair_%1.nif").arg(look.hairstyle, 2, 10, QChar('0')));
        if (nif.isEmpty() || !view.attach(nif_viewer::bytesOf(nif), nif, "hair", place_of(db, {}), brick_color(db, look.haircolor)))
            missing << QString("hair %1").arg(look.hairstyle);
    }
    return missing;
}

} // namespace resource_manager
