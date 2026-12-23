#pragma once
// minifig.h — puts a minifig together as the client does: the shared body, a texture painted from
// the Flash movies of shirt, legs and face (torsos.gfx and faces.gfx say how), hair, and what it wears.
//
// Checked against 1.10.64, except that metal and other special colors are plain here. Skin and
// hands are always the same yellow; the columns headcolor, lefthand and righthand do nothing.

#include "db_manager.h"

#include <QColor>
#include <QImage>
#include <optional>

namespace nif_viewer { class NifGLWidget; }

namespace cdclient_manager {

struct MinifigLook {
    // MinifigComponent. Colors are BrickColors.id, the rest numbers of the decals.
    int chest = 0, legs = 0, hairstyle = 0, haircolor = 0, chestdecal = 0, eyebrows = 1, eyes = 1, mouth = 1;
    std::vector<qlonglong> wears;  // items

    bool operator==(const MinifigLook&) const = default;
};

// The looks and clothes of an object. False if it is not a minifig.
bool copy_looks(DbManager& db, qlonglong object, MinifigLook& look);

QColor brick_color(DbManager& db, int id);
// ItemComponent.color1 of an item, if it has one.
std::optional<QColor> item_color(DbManager& db, qlonglong item);
// 512 x 512, for the body's texture coordinates. Worn shirts and trousers go over the look's own.
QImage minifig_texture(DbManager& db, const QString& res, const MinifigLook& look);

// After the body was loaded into the view: paints it and adds hair and items. Returns what
// could not be shown.
QStringList dress_minifig(nif_viewer::NifGLWidget& view, DbManager& db, const QString& res, const MinifigLook& look);

} // namespace cdclient_manager
