#include "client_unpack.h"
#include "client_mods.h"
#include "db_manager.h"
#include "zone_edit.h"

#include "netdevil/archive/manifest/manifest.h"
#include "netdevil/archive/pk/pack_catalog.h"
#include "netdevil/archive/pk/pk_reader.h"
#include "netdevil/archive/pki/pki_reader.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>

namespace resource_manager {

using lu::assets::ManifestFile;
using lu::assets::PackIndexEntry;

// One entry of a folder, whatever the case. Empty: it is not there
static QString inside(const QString& folder, const QString& name) {
    const QString exact = folder + "/" + name;
    if (QFileInfo::exists(exact)) return exact;
    for (const QString& e : QDir(folder).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
        if (e.compare(name, Qt::CaseInsensitive) == 0) return folder + "/" + e;
    return {};
}

static QString inside(QString folder, std::initializer_list<const char*> names) {
    for (const char* n : names) {
        folder = inside(folder, QString(n));
        if (folder.isEmpty()) return {};
    }
    return folder;
}

// By path in lower case. hotfix.txt is read after trunk.txt, so its lines count more
static std::map<QString, ManifestFile> listed(const PackedClient& c) {
    std::map<QString, ManifestFile> out;
    for (const char* name : {"trunk.txt", "hotfix.txt"}) {
        const QString path = inside(c.root, {"versions", name});
        if (path.isEmpty()) continue;
        const QByteArray text = file_bytes(path);
        for (auto& f : lu::assets::manifest_parse({text.constData(), static_cast<size_t>(text.size())})) {
            const QString key = QString::fromStdString(f.path).replace('\\', '/').toLower();
            if (key.startsWith("client/") && !key.contains("../")) out[key] = std::move(f);
        }
    }
    return out;
}

static bool is_pack(const QString& path) { return path.startsWith("res/pack/", Qt::CaseInsensitive); }

PackedClient find_packed_client(const QString& folder) {
    const QString start = QDir(folder).absolutePath();
    for (const QString& root : {start, QDir::cleanPath(start + "/.."), QDir::cleanPath(start + "/../..")}) {
        PackedClient c{root, inside(root, QString("client")), 0, 0};
        if (c.client.isEmpty() || inside(c.client, {"res", "pack"}).isEmpty()) continue;
        if (inside(root, {"versions", "primary.pki"}).isEmpty()) throw DbError("The packs are there, but not versions/primary.pki, which says what is in them.");
        const auto files = listed(c);
        if (files.empty()) throw DbError("The packs are there, but not versions/trunk.txt, which has the names of the files in them.");
        for (const auto& [path, f] : files) if (!is_pack(path.mid(7))) c.size += static_cast<qint64>(f.size);
        c.files = static_cast<int>(files.size());
        return c;
    }
    throw DbError("There is no packed client in " + start.toStdString() + ". It has a folder client with res/pack in it, and beside it a folder versions.");
}

QByteArray with_boot_setting(const QByteArray& boot, const QByteArray& name, const QByteArray& value) {
    QList<QByteArray> lines = boot.split('\n');
    for (QByteArray& line : lines) {
        if (!line.trimmed().toUpper().startsWith(name.toUpper() + "=")) continue;
        QByteArray end = line.endsWith('\r') ? "\r" : "";
        if (line.trimmed().endsWith(',')) end.prepend(',');
        line = name + "=" + value + end;
        return lines.join('\n');
    }
    // Each line ends with a comma, but the last
    const QByteArray end = boot.contains("\r\n") ? "\r\n" : "\n";
    return boot.isEmpty() ? name + "=" + value : name + "=" + value + "," + end + boot;
}

namespace {

class Pack {
public:
    explicit Pack(const QString& path) : file_(path) {
        if (!file_.open(QIODevice::ReadOnly)) throw DbError("Could not read " + path.toStdString() + ": " + file_.errorString().toStdString());
        const uchar* at = file_.map(0, file_.size());
        if (!at) throw DbError("Could not read " + path.toStdString() + ": " + file_.errorString().toStdString());
        archive_.emplace(std::span<const uint8_t>(at, static_cast<size_t>(file_.size())));
    }
    const lu::assets::PkArchive& operator*() const { return *archive_; }

private:
    QFile file_;
    std::optional<lu::assets::PkArchive> archive_;
};

std::string md5_of(const PackIndexEntry& e) {
    std::string s(e.uncompressed_hash, strnlen(e.uncompressed_hash, 32));
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

Unpacking unpack_client(const PackedClient& packed, const QString& target, const std::function<bool(int, int, const QString&)>& progress) {
    const QString to = QDir(target).absolutePath();
    if (QFileInfo::exists(to) && !QDir(to).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) throw DbError(to.toStdString() + " is not empty. Choose a new folder.");
    if ((to + "/").startsWith(QFileInfo(packed.root).absoluteFilePath() + "/")) throw DbError("Choose a folder outside the client.");
    const bool was_there = QFileInfo::exists(to);
    if (!QDir().mkpath(to)) throw DbError("Could not make " + to.toStdString() + ".");
    struct TakeBack {
        QString folder;
        bool keep_folder, done = false;
        ~TakeBack() {
            if (done) return;
            QDir(folder).removeRecursively();
            if (keep_folder) QDir().mkpath(folder);
        }
    } back{to, was_there};
    if (const QStorageInfo disk(to); disk.isValid() && disk.bytesAvailable() < packed.size + (qint64(1) << 29))
        throw DbError(QString("There is not enough room: the copy needs %1 GB, and %2 GB are free.").arg((packed.size >> 20) / 1024.0, 0, 'f', 1).arg((disk.bytesAvailable() >> 20) / 1024.0, 0, 'f', 1).toStdString());

    Unpacking out;
    out.client = to + "/client";
    const auto files = listed(packed);
    int done = 0;
    const int all = static_cast<int>(files.size());
    auto tell = [&](const QString& now) {
        if (progress && !progress(std::min(done, all), all, now)) throw DbError("Stopped. Nothing was kept.");
    };
    auto write = [&](const QString& path, const char* bytes, qint64 size) {
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) throw DbError("Could not make the folder of " + path.toStdString() + ".");
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes, size) != size || !f.flush()) throw DbError("Could not write " + path.toStdString() + ": " + f.errorString().toStdString());
    };

    // What lies beside the packs, first: the game takes the packed one if there are both
    for (const char* part : {"client", "versions"}) {
        const QString from = inside(packed.root, QString(part));
        const QDir root(from);
        for (QDirIterator i(from, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); i.hasNext();) {
            const QString path = i.next(), place = root.relativeFilePath(path);
            if (std::string(part) == "client" && is_pack(place)) continue;
            const QString copy = to + "/" + part + "/" + place;
            if (!QDir().mkpath(QFileInfo(copy).absolutePath()) || !QFile::copy(path, copy)) throw DbError("Could not copy " + path.toStdString() + ".");
            QFile::setPermissions(copy, QFile::permissions(copy) | QFile::WriteOwner | QFile::WriteUser);
            if (++out.copied % 50 == 0) tell(place);
        }
    }

    // Which pack has it
    std::map<uint32_t, std::vector<const ManifestFile*>> by_key;
    std::unordered_map<uint32_t, uint32_t> catalog;
    std::vector<QString> packs;
    try {
        const QByteArray index = file_bytes(inside(packed.root, {"versions", "primary.pki"}));
        const auto pki = lu::assets::pki_parse({reinterpret_cast<const uint8_t*>(index.constData()), static_cast<size_t>(index.size())});
        catalog = pki.crc_to_pack;
        for (size_t i = 0; i < pki.pack_paths.size(); ++i) packs.push_back(QString::fromStdString(pki.pack_path_normalized(i)).toLower().section("res/pack/", -1));
    } catch (const DbError&) {
        throw;
    } catch (const std::exception& e) {
        throw DbError(std::string("versions/primary.pki cannot be read: ") + e.what());
    }
    std::map<const ManifestFile*, bool> got;
    std::map<const ManifestFile*, QString> place;
    for (const auto& [path, f] : files) {
        if (is_pack(path.mid(7))) continue;
        place[&f] = path;
        const uint32_t key = lu::assets::pack_catalog_key(f.path);
        if (path.startsWith("client/res/") && catalog.contains(key)) by_key[key].push_back(&f);
    }
    // Into the folder as it is spelled there
    std::map<QString, QString> folders;
    auto spelled = [&](const QString& path) {
        const QString folder = path.section('/', 0, -2);
        auto [at, added] = folders.try_emplace(folder);
        if (added) {
            QString now = to;
            for (const QString& part : folder.split('/')) {
                const QString there = inside(now, part);
                now = there.isEmpty() ? now + "/" + part : there;
            }
            at->second = now;
        }
        const QString there = QFileInfo::exists(at->second) ? inside(at->second, path.section('/', -1)) : QString();
        return there.isEmpty() ? at->second + "/" + path.section('/', -1) : there;
    };
    const QString folder = inside(packed.client, {"res", "pack"});
    QStringList names;  // those for single languages are in folders of their own
    for (QDirIterator i(folder, {"*.pk"}, QDir::Files, QDirIterator::Subdirectories); i.hasNext();) names << QDir(folder).relativeFilePath(i.next());
    names.sort();
    for (const QString& name : names) {
        std::optional<Pack> pack;
        try {
            pack.emplace(folder + "/" + name);
        } catch (const lu::assets::PkError& e) {
            throw DbError(name.toStdString() + " cannot be read: " + e.what());
        }
        std::vector<PackIndexEntry> records;
        (**pack).for_each([&](size_t, const PackIndexEntry& e) { records.push_back(e); });
        for (const PackIndexEntry& e : records) {
            const auto found = by_key.find(e.crc);
            if (found == by_key.end()) {
                out.unnamed += catalog.contains(e.crc) && packs[catalog.at(e.crc)] == name.toLower();
                continue;
            }
            const bool read_here = packs[catalog.at(e.crc)] == name.toLower();
            const std::string md5 = md5_of(e);
            // Two paths can have one key; then the checksum tells which this is. A copy in another
            // pack than the index says is only good if it is exactly what the list has
            const ManifestFile* file = nullptr;
            for (const ManifestFile* f : found->second) if (f->md5 == md5) file = f;
            const bool exact = file != nullptr;
            if (!file && read_here && found->second.size() == 1) file = found->second.front();
            if (!file) continue;
            if (const auto had = got.find(file); had != got.end() && (had->second || !exact)) continue;
            std::vector<uint8_t> bytes;
            try {
                bytes = (**pack).extract(e);
            } catch (const std::exception&) {
                continue;  // then it is missing, unless another pack has it
            }
            const bool good = QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())), QCryptographicHash::Md5).toHex().toStdString() == file->md5;
            const QString path = place.at(file);
            write(spelled(path), reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
            if (got.try_emplace(file, false).second) ++out.unpacked;
            got[file] = good;
            if (++done % 50 == 0) tell(path);
        }
    }
    for (const auto& [f, path] : place) {
        if (const auto had = got.find(f); had != got.end()) {
            if (!had->second) out.damaged << path;
        } else if (!QFileInfo(spelled(path)).isFile()) {
            const QString language = path.contains("/_loc/") ? path.section("/_loc/", 1).section('/', 0, 0) : QString();
            if (!language.isEmpty() && inside(folder, {"_loc", language.toUtf8().constData()}).isEmpty()) ++out.other_languages;
            else out.missing << path;
        }
    }
    QString boot = inside(out.client, QString("boot.cfg"));
    if (boot.isEmpty()) boot = out.client + "/boot.cfg";
    QByteArray settings = QFileInfo::exists(boot) ? file_bytes(boot) : QByteArray();
    settings = with_boot_setting(with_boot_setting(settings, "USE_CATALOG", "7:0"), "MANIFESTFILE", "0:");
    write(boot, settings.constData(), settings.size());
    done = all;
    tell("boot.cfg");
    back.done = true;
    return out;
}

} // namespace resource_manager
