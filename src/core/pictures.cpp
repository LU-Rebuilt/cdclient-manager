#include "pictures.h"
#include "client_files.h"
#include "client_mods.h"
#include "dds_encoder.h"
#include "goods.h"
#include "model_animations.h"
#include "relations.h"

#include "gamebryo/nif/nif_reader.h"
#include "gamebryo/nif/nif_texture.h"
#include "microsoft/dds/dds_reader.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QRegularExpression>
#include <algorithm>
#include <deque>

namespace resource_manager {

using lu::assets::DdsImage;

namespace {

constexpr const char* kFolder = "textures/ui/mods";

std::span<const uint8_t> span_of(const QByteArray& b) { return {reinterpret_cast<const uint8_t*>(b.constData()), static_cast<size_t>(b.size())}; }
QByteArray bytes_of(const std::vector<uint8_t>& b) { return {reinterpret_cast<const char*>(b.data()), static_cast<qsizetype>(b.size())}; }

QImage to_qt(const DdsImage& d) {
    return QImage(d.rgba.data(), static_cast<int>(d.width), static_cast<int>(d.height), static_cast<qsizetype>(d.width) * 4, QImage::Format_RGBA8888).copy();
}

DdsImage from_qt(const QImage& picture) {
    const QImage image = picture.convertToFormat(QImage::Format_RGBA8888);
    DdsImage out{static_cast<uint32_t>(image.width()), static_cast<uint32_t>(image.height()), {}};
    out.rgba.reserve(static_cast<size_t>(image.width()) * static_cast<size_t>(image.height()) * 4);
    for (int y = 0; y < image.height(); ++y) out.rgba.insert(out.rgba.end(), image.constScanLine(y), image.constScanLine(y) + image.width() * 4);
    return out;
}

// Not every Qt has a plugin for these. Null: not a TGA, or broken.
QImage read_tga(const QByteArray& data) {
    auto at = [&](qsizetype i) { return static_cast<int>(static_cast<uint8_t>(data[i])); };
    if (data.size() < 18) return {};
    const int kind = at(2), mapped = at(1), width = at(12) | at(13) << 8, height = at(14) | at(15) << 8, bits = at(16), how = at(17);
    const bool runs = kind >= 9, palette = (kind & 7) == 1, gray = (kind & 7) == 3;
    if ((kind & 7) < 1 || (kind & 7) > 3 || (kind & ~11) || mapped > 1 || palette != (mapped == 1) || !width || !height || width > 16384 || height > 16384) return {};
    if (palette || gray ? bits != 8 : bits != 15 && bits != 16 && bits != 24 && bits != 32) return {};
    qsizetype pos = 18 + at(0);
    auto color = [&](qsizetype i, int depth) -> QRgb {
        if (depth == 8) return qRgb(at(i), at(i), at(i));
        if (depth < 24) {
            const int v = at(i) | at(i + 1) << 8;
            auto wide = [](int c) { return c << 3 | c >> 2; };
            return qRgb(wide(v >> 10 & 31), wide(v >> 5 & 31), wide(v & 31));
        }
        return qRgba(at(i + 2), at(i + 1), at(i), depth == 32 ? at(i + 3) : 255);
    };
    const int first = at(3) | at(4) << 8, count = at(5) | at(6) << 8, depth = at(7), step = (depth + 7) / 8;
    std::vector<QRgb> colors;
    if (mapped) {
        if ((depth != 15 && depth != 16 && depth != 24 && depth != 32) || data.size() < pos + qsizetype{count} * step) return {};
        for (int i = 0; i < count; ++i, pos += step) colors.push_back(color(pos, depth));
    }
    const int size = (bits + 7) / 8;
    std::vector<QRgb> pixels;
    const auto wanted = static_cast<size_t>(width) * static_cast<size_t>(height);
    auto pixel = [&](qsizetype i) -> std::optional<QRgb> {
        if (i + size > data.size()) return {};
        if (!palette) return color(i, bits);
        const int k = at(i) - first;
        return k >= 0 && k < static_cast<int>(colors.size()) ? std::optional(colors[static_cast<size_t>(k)]) : std::nullopt;
    };
    while (pixels.size() < wanted) {
        int more = 1;
        bool same = false;
        if (runs) {
            if (pos >= data.size()) return {};
            more = (at(pos) & 127) + 1;
            same = at(pos++) & 128;
        }
        for (int i = 0; i < more && pixels.size() < wanted; ++i) {
            const auto p = pixel(pos);
            if (!p) return {};
            pixels.push_back(*p);
            if (!same || i == more - 1) pos += size;
        }
    }
    // Some programs write 32 bits and leave the alpha empty, and say so
    const bool no_alpha = bits == 32 && !(how & 15) && std::all_of(pixels.begin(), pixels.end(), [](QRgb p) { return qAlpha(p) == 0; });
    QImage out(width, height, QImage::Format_ARGB32);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const QRgb p = pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
            out.setPixel(how & 16 ? width - 1 - x : x, how & 32 ? y : height - 1 - y, no_alpha ? p | 0xff000000 : p);
        }
    return out;
}

// Clear pixels get the color of those beside them, which the game mixes in at the edges.
void spread_color(DdsImage& image) {
    const int width = static_cast<int>(image.width), height = static_cast<int>(image.height);
    std::vector<int> known(static_cast<size_t>(width) * static_cast<size_t>(height));  // when it got its color; 0: not yet
    std::deque<int> next;
    for (size_t i = 0; i < known.size(); ++i)
        if (image.rgba[i * 4 + 3]) {
            known[i] = 1;
            next.push_back(static_cast<int>(i));
        }
    auto around = [&](int i, const auto& step) {
        for (int y = std::max(0, i / width - 1); y <= std::min(height - 1, i / width + 1); ++y)
            for (int x = std::max(0, i % width - 1); x <= std::min(width - 1, i % width + 1); ++x) step(static_cast<size_t>(y * width + x));
    };
    while (!next.empty()) {
        const int from = next.front();
        next.pop_front();
        const int turn = known[static_cast<size_t>(from)] + 1;
        around(from, [&](size_t to) {
            if (known[to]) return;
            int sum[3] = {}, n = 0;
            around(static_cast<int>(to), [&](size_t k) {
                if (!known[k] || known[k] >= turn) return;
                for (size_t c = 0; c < 3; ++c) sum[c] += image.rgba[k * 4 + c];
                ++n;
            });
            for (size_t c = 0; c < 3 && n; ++c) image.rgba[to * 4 + c] = static_cast<uint8_t>(sum[c] / n);
            known[to] = turn;
            next.push_back(static_cast<int>(to));
        });
    }
}

lu::assets::DdsPixelFormat packed(uint32_t four_cc) { return {32, lu::assets::DDPF_FOURCC, four_cc, 0, 0, 0, 0, 0}; }

QByteArray encoded(DdsImage image, const lu::assets::DdsPixelFormat& format, bool levels) {
    try {
        const auto all = levels ? dds_levels(std::move(image)) : std::vector<DdsImage>{std::move(image)};
        return bytes_of(dds_encode(all, format));
    } catch (const lu::assets::DdsError& e) {
        throw DbError(e.what());
    }
}

QByteArray content(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) throw DbError("Could not read " + path.toStdString() + ": " + f.errorString().toStdString());
    return f.readAll();
}

std::filesystem::path std_path(const QString& path) { return std::filesystem::path(path.toStdU16String()); }

} // namespace

QImage open_picture(const QString& path) {
    const QByteArray bytes = content(path);
    QImage out;
    if (bytes.startsWith("DDS ")) {
        try {
            out = to_qt(lu::assets::dds_decode(span_of(bytes)));
        } catch (const std::exception& e) {
            throw DbError(e.what());
        }
    } else {
        QImageReader reader(path);
        reader.setDecideFormatFromContent(true);
        reader.setAutoTransform(true);  // photos that were taken on the side
        if (!path.endsWith(".tga", Qt::CaseInsensitive)) out = reader.read();
        if (out.isNull()) out = read_tga(bytes);
    }
    if (out.isNull()) throw DbError(QFileInfo(path).fileName().toStdString() + " is not a picture this program can read. PNG, JPG, BMP, TGA and DDS work.");
    if (out.width() > 16384 || out.height() > 16384) throw DbError("The picture is larger than 16384 x 16384.");
    return out.convertToFormat(QImage::Format_RGBA8888);
}

QImage decode_dds(const QByteArray& dds) {
    try {
        return to_qt(lu::assets::dds_decode(span_of(dds)));
    } catch (const std::exception&) {
        return {};
    }
}

DdsAbout about_dds(const QByteArray& dds) {
    DdsAbout out;
    try {
        const auto d = lu::assets::dds_parse_header(span_of(dds));
        const auto& f = d.header.pixel_format;
        out.size = QSize(static_cast<int>(d.width), static_cast<int>(d.height));
        out.levels = static_cast<int>(d.mip_count);
        out.format = d.is_compressed ? QString::fromLatin1(reinterpret_cast<const char*>(span_of(dds).data()) + 84, 4) : QString("%1 bit").arg(f.rgb_bit_count);
        const bool known = d.is_compressed ? out.format == "DXT1" || out.format == "DXT3" || out.format == "DXT5"
                                           : (f.flags & lu::assets::DDPF_RGB) && (f.rgb_bit_count == 16 || f.rgb_bit_count == 24 || f.rgb_bit_count == 32);
        out.plain = known && !(d.header.caps2 & (lu::assets::DDSCAPS2_CUBEMAP | lu::assets::DDSCAPS2_VOLUME));
    } catch (const std::exception&) {}
    return out;
}

bool has_soft_alpha(const QImage& picture) {
    const DdsImage d = from_qt(picture);
    for (size_t i = 3; i < d.rgba.size(); i += 4)
        if (d.rgba[i] > 0 && d.rgba[i] < 255) return true;
    return false;
}

bool has_alpha(const QImage& picture) {
    const DdsImage d = from_qt(picture);
    for (size_t i = 3; i < d.rgba.size(); i += 4)
        if (d.rgba[i] < 255) return true;
    return false;
}

QImage solid(const QImage& picture) {
    DdsImage d = from_qt(picture);
    for (size_t i = 3; i < d.rgba.size(); i += 4) d.rgba[i] = 255;
    return to_qt(d);
}

QImage alpha_only(const QImage& picture) {
    DdsImage d = from_qt(picture);
    for (size_t i = 0; i < d.rgba.size(); i += 4) {
        d.rgba[i] = d.rgba[i + 1] = d.rgba[i + 2] = d.rgba[i + 3];
        d.rgba[i + 3] = 255;
    }
    return to_qt(d);
}

QImage with_alpha_of(const QImage& picture, const QImage& other) {
    if (picture.isNull() || other.isNull()) return picture;
    DdsImage d = from_qt(picture);
    const DdsImage alpha = dds_resized(from_qt(other), d.width, d.height, false);
    for (size_t i = 3; i < d.rgba.size(); i += 4) d.rgba[i] = alpha.rgba[i];
    return to_qt(d);
}

bool needs_filling(const QImage& picture) {
    const DdsImage d = from_qt(picture);
    const uint8_t* first = nullptr;
    bool solid = false;
    size_t clear = 0, others = 0;
    for (size_t i = 0; i < d.rgba.size(); i += 4) {
        const uint8_t* p = &d.rgba[i];
        if (p[3]) {
            solid = true;
            continue;
        }
        if (!first) first = p;
        ++clear;
        others += !std::equal(p, p + 3, first);
    }
    return solid && clear && others * 20 <= clear;  // else somebody chose these colors
}

QImage filled(const QImage& picture) {
    DdsImage d = from_qt(picture);
    spread_color(d);
    return to_qt(d);
}

QImage for_saving(const QImage& picture) {
    const DdsImage d = from_qt(picture);
    for (size_t i = 3; i < d.rgba.size(); i += 4)
        if (d.rgba[i]) return picture;
    return solid(picture);
}

// ---- icons ------------------------------------------------------------------

bool names_icon(const std::string& table, const std::string& column) {
    const Relation* r = relation_of(table, column);
    return r && r->parent == std::string("Icons");
}

QSize usual_icon_size(const std::string& table, const std::string& column) {
    // Counted in 1.10.64: the size most rows of the column have
    if (table == "Missions") return {64, 64};
    if (table == "MissionTasks" || table == "ItemSets") return {256, 256};
    if (table == "MissionText" && column == "IconID") return {256, 512};
    if (table == "WhatsCoolNewsAndTips") return {768, 512};
    return {128, 128};
}

QImage fitted_icon(const QImage& picture, const QSize& size) {
    if (picture.isNull() || size.isEmpty()) throw DbError("The picture is empty.");
    const QSize inner = picture.size().scaled(size, Qt::KeepAspectRatio).expandedTo({1, 1});
    const QImage scaled = to_qt(dds_resized(from_qt(picture), static_cast<uint32_t>(inner.width()), static_cast<uint32_t>(inner.height()), true));
    QImage out(size, QImage::Format_RGBA8888);
    out.fill(Qt::transparent);
    const int left = (size.width() - inner.width()) / 2, top = (size.height() - inner.height()) / 2;
    for (int y = 0; y < inner.height(); ++y)  // not with a QPainter, which drops the color of clear pixels
        std::copy(scaled.constScanLine(y), scaled.constScanLine(y) + inner.width() * 4, out.scanLine(top + y) + left * 4);
    return out;
}

QByteArray icon_dds(const QImage& picture, const QSize& size) {
    DdsImage image = from_qt(fitted_icon(picture, size));
    spread_color(image);
    return encoded(std::move(image), packed(lu::assets::FOURCC_DXT5), false);
}

QString icon_file(DbManager& db, const std::string& table, int64_t rowid, const std::string& column) {
    const QString res = res_folder(db.path());
    const QVariant row(static_cast<qlonglong>(rowid));
    try {
        const QString own = client_file(res, db.first("SELECT i.IconPath FROM " + DbManager::quoted(table) + " t JOIN Icons i ON i.IconID=t." + DbManager::quoted(column) + " WHERE t.rowid=? LIMIT 1;", {row}).toString());
        if (!own.isEmpty() || table != "RenderComponent") return own;
        return client_file(res, db.first("SELECT icon_asset FROM RenderComponent WHERE rowid=?;", {row}).toString());
    } catch (const DbError&) {
        return {};
    }
}

QString free_icon_name(const QString& res, const QString& wish) {
    static const QRegularExpression others("[^A-Za-z0-9_-]+"), ends("^_+|_+$");
    QString name = QString(wish).replace(others, "_").replace(ends, "").left(60);
    if (name.isEmpty()) name = "icon";
    for (int i = 1;; ++i) {
        const QString full = i == 1 ? name : QString("%1_%2").arg(name).arg(i);
        const QString file = QString("%1/%2.dds").arg(kFolder, full);
        if (client_file(res, file).isEmpty() && !allowed_file("res/" + file).isEmpty()) return full;
    }
}

qlonglong new_icon(Batch& b, const std::string& table, int64_t rowid, const std::string& column, const QString& name, const QByteArray& dds) {
    if (!names_icon(table, column)) throw DbError(table + "." + column + " does not hold an icon.");
    const QString res = res_folder(b.db.path());
    if (name.isEmpty() || free_icon_name(res, name) != name)
        throw DbError("\"" + name.toStdString() + "\" cannot be the name: use letters, digits, - and _, and a name that no other new icon has.");
    const QString file = QString("%1/%2.dds").arg(kFolder, name);
    b.put_file("res/" + file, dds);
    const QString path = "..\\..\\" + QString(file).replace('/', '\\');  // as the client's own rows have it
    const qlonglong id = free_number(b.db, "Icons", "IconID");
    b.insert("Icons", {{"IconID", id}, {"IconPath", path}});
    b.set(table, rowid, column, id);
    if (table == "RenderComponent") b.set(table, rowid, "icon_asset", path);
    return id;
}

// ---- textures of models -----------------------------------------------------

std::vector<ModelTexture> textures_of(const QString& nif) {
    std::vector<ModelTexture> out;
    lu::assets::NifFile model;
    try {
        model = lu::assets::nif_parse(nif_viewer::bytesOf(nif));
    } catch (const std::exception&) {
        return out;
    }
    lu::assets::NifTextureFinder finder;
    for (const auto& t : model.textures) {
        ModelTexture one;
        one.name = QString::fromLatin1(t.filename.c_str()).replace('\\', '/').section('/', -1);
        one.inside = t.pixel_data_ref >= 0;
        try {
            if (one.inside) {
                one.picture = to_qt(lu::assets::nif_embedded_texture(model, t.pixel_data_ref));
            } else if (const auto found = finder.find(std_path(nif), t.filename)) {
                one.file = QString::fromStdU16String(found->generic_u16string());
                const QByteArray bytes = content(one.file);
                one.about = about_dds(bytes);
                one.picture = one.about.format.isEmpty() ? QImage::fromData(bytes) : decode_dds(bytes);
            }
        } catch (const std::exception&) {}  // it is listed without a picture
        if (one.name.isEmpty()) one.name = QString("picture %1").arg(t.block_index);
        const bool known = std::any_of(out.begin(), out.end(), [&](const ModelTexture& o) { return !one.inside && !o.inside && o.name.compare(one.name, Qt::CaseInsensitive) == 0; });
        if (!known) out.push_back(std::move(one));
    }
    return out;
}

QByteArray texture_dds(const QImage& picture, const QByteArray& old, const QSize& size, const QString& format, const QByteArray& as_file) {
    const DdsAbout was = about_dds(old);
    if (!was.plain) throw DbError(was.format.isEmpty() ? "The texture is not a .dds file." : "This kind of texture (a cube, a volume or a rare format) cannot be replaced here.");
    if (picture.isNull()) throw DbError("The picture is empty.");
    lu::assets::DdsPixelFormat kind = lu::assets::dds_parse_header(span_of(old)).header.pixel_format;
    if (format == "DXT1") kind = packed(lu::assets::FOURCC_DXT1);
    else if (format == "DXT3") kind = packed(lu::assets::FOURCC_DXT3);
    else if (format == "DXT5") kind = packed(lu::assets::FOURCC_DXT5);
    else if (!format.isEmpty() && format != was.format) throw DbError("Only DXT1, DXT3 and DXT5 can be chosen.");
    const QSize to = size.isEmpty() ? was.size : size;
    if (const DdsAbout given = about_dds(as_file); given.plain && given.size == to && (given.levels > 1) == (was.levels > 1)) {
        const auto d = lu::assets::dds_parse_header(span_of(as_file));
        const auto& f = d.header.pixel_format;
        if (!d.truncated() && f.flags == kind.flags && (f.flags & lu::assets::DDPF_FOURCC ? f.four_cc == kind.four_cc
            : f.rgb_bit_count == kind.rgb_bit_count && f.r_bit_mask == kind.r_bit_mask && f.g_bit_mask == kind.g_bit_mask && f.b_bit_mask == kind.b_bit_mask && f.a_bit_mask == kind.a_bit_mask))
            return as_file;
    }
    // Every channel on its own: the alpha of these says where the brick's color shows through
    return encoded(dds_resized(from_qt(picture), static_cast<uint32_t>(to.width()), static_cast<uint32_t>(to.height()), false), kind, was.levels > 1);
}

void replace_texture(Batch& b, const QString& file, const QByteArray& dds) {
    const QString place = QDir(res_folder(b.db.path())).relativeFilePath(QFileInfo(file).canonicalFilePath());
    if (place.startsWith("..") || QDir::isAbsolutePath(place)) throw DbError(file.toStdString() + " is not in the client's res folder.");
    b.put_file("res/" + place, dds);
}

QStringList models_with(const QString& res, const QString& file, const std::function<bool(int, int)>& progress) {
    QStringList models, out;
    for (QDirIterator i(res, {"*.nif"}, QDir::Files, QDirIterator::Subdirectories); i.hasNext();) models << i.next();
    models.sort();
    const QByteArray stem = QFileInfo(file).completeBaseName().toLower().toLatin1() + '.';  // the model may say .tga
    const QString wanted = QFileInfo(file).canonicalFilePath();
    lu::assets::NifTextureFinder finder(std_path(res));
    for (qsizetype n = 0; n < models.size(); ++n) {
        if (progress && !progress(static_cast<int>(n), static_cast<int>(models.size()))) break;
        QFile f(models[n]);
        if (!f.open(QIODevice::ReadOnly)) continue;
        const QByteArray bytes = f.readAll();
        if (!bytes.toLower().contains(stem)) continue;
        try {  // files in other folders can have the same name
            for (const auto& t : lu::assets::nif_parse(span_of(bytes)).textures) {
                if (t.pixel_data_ref >= 0) continue;
                const auto found = finder.find(std_path(models[n]), t.filename);
                if (!found || QFileInfo(QString::fromStdU16String(found->generic_u16string())).canonicalFilePath() != wanted) continue;
                out << QDir(res).relativeFilePath(models[n]);
                break;
            }
        } catch (const std::exception&) {}  // the game cannot read it either
    }
    return out;
}

} // namespace resource_manager
