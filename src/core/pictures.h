#pragma once
// pictures.h — a modder's pictures as icons and textures of the game.
//
// What the files of 1.10.64 are: every icon that a row of Icons names and that is there (2954) is
// DXT5, and 2135 of them have no mip levels; 2243 are 128 x 128, 626 are 256 x 256. Textures of
// models (1126) are DXT1 (375), DXT5 (410), DXT3 (240) or uncompressed (101), with all levels down
// to 1 x 1 (633) or with none, from 4 x 4 to 2048 x 2048 and larger. So an icon is made as DXT5
// without levels in the size usual for its column, and a texture like the one it replaces.

#include "editor.h"

#include <QImage>
#include <QSize>
#include <QStringList>
#include <functional>
#include <vector>

namespace resource_manager {

// PNG, JPG, BMP, TGA or DDS, as RGBA8888. Throws DbError.
QImage open_picture(const QString& path);
// Null if it is not a DDS that can be shown.
QImage decode_dds(const QByteArray& dds);

struct DdsAbout {
    QSize size;
    int levels = 1;
    QString format;      // "DXT5", "32 bit"; empty: not a DDS
    bool plain = false;  // one flat picture in a format that can be written: no cube, no volume
};
DdsAbout about_dds(const QByteArray& dds);

// Whether some pixels are neither quite clear nor quite solid, which DXT1 cannot have.
bool has_soft_alpha(const QImage& picture);
bool has_alpha(const QImage& picture);  // some are not quite solid

// Many textures of models are clear all over, or in part: there alpha says where the color of the
// part shows, or nothing. These help to change only their colors.
QImage solid(const QImage& picture);
QImage alpha_only(const QImage& picture);                            // as shades of gray
QImage with_alpha_of(const QImage& picture, const QImage& other);    // scaled to fit
// Drawing programs leave clear pixels black, and the game mixes that in at the edges. This gives
// them the color of those beside them. needs_filling: some are clear, and nearly all of these alike.
bool needs_filling(const QImage& picture);
QImage filled(const QImage& picture);
// What to write for other programs: a picture that is clear all over would look empty there.
QImage for_saving(const QImage& picture);

// ---- icons ------------------------------------------------------------------

// Columns that hold the number of a row of Icons, and the size their icons mostly have.
bool names_icon(const std::string& table, const std::string& column);
QSize usual_icon_size(const std::string& table, const std::string& column);
// Whole and undistorted in the middle, the rest clear.
QImage fitted_icon(const QImage& picture, const QSize& size);
QByteArray icon_dds(const QImage& picture, const QSize& size);

// The file of the cell's icon, among the client's; empty: there is none. Objects without one there
// may still name a file themselves.
QString icon_file(DbManager& db, const std::string& table, int64_t rowid, const std::string& column);
// Letters, digits, - and _ only, and none that is there already: "sword", then "sword_2".
QString free_icon_name(const QString& res, const QString& wish);
// The file below textures/ui/mods, a row of Icons, and the cell. The game shows the file that
// RenderComponent.icon_asset names for loot on the ground, so there it is set as well.
// Returns the IconID.
qlonglong new_icon(Batch& batch, const std::string& table, int64_t rowid, const std::string& column, const QString& name, const QByteArray& dds);

// ---- textures of models -----------------------------------------------------

struct ModelTexture {
    QString name;    // as the model has it
    QString file;    // empty: not among the client's files, or inside the model
    QImage picture;  // null: cannot be shown
    DdsAbout about;
    bool inside = false;
};
std::vector<ModelTexture> textures_of(const QString& nif);

// A picture in place of a texture. Its size and format are the old one's, or others: format is
// "DXT1", "DXT3" or "DXT5". A DDS file that is like that already goes in as it is.
QByteArray texture_dds(const QImage& picture, const QByteArray& old, const QSize& size = {}, const QString& format = {}, const QByteArray& as_file = {});
// file: where it is, below the client's res folder.
void replace_texture(Batch& batch, const QString& file, const QByteArray& dds);

// The models of the client that get this file as a texture, by their path below res. progress:
// how many of how many files were read; false stops it, and then the list is not whole.
QStringList models_with(const QString& res, const QString& file, const std::function<bool(int, int)>& progress = {});

} // namespace resource_manager
