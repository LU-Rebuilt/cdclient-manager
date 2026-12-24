#include "zip_file.h"
#include "db_manager.h"

#include <QDataStream>
#include <algorithm>
#include <limits>
#include <zlib.h>

namespace cdclient_manager {

namespace {

constexpr quint32 kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50;

QByteArray numbers(std::initializer_list<std::pair<quint32, int>> list) {  // value, bytes
    QByteArray out;
    for (const auto& [value, bytes] : list)
        for (int i = 0; i < bytes; ++i) out += static_cast<char>(value >> (8 * i));
    return out;
}

quint32 number(const QByteArray& from, qsizetype at, int bytes) {
    if (at < 0 || at + bytes > from.size()) throw DbError("The .zip file is damaged.");
    quint32 out = 0;
    for (int i = 0; i < bytes; ++i) out |= static_cast<quint32>(static_cast<uchar>(from[at + i])) << (8 * i);
    return out;
}

quint32 checksum(const QByteArray& b) { return static_cast<quint32>(crc32(0, reinterpret_cast<const Bytef*>(b.constData()), static_cast<uInt>(b.size()))); }

} // namespace

ZipWriter::ZipWriter(const QString& path) : file_(path) {
    if (!file_.open(QIODevice::WriteOnly)) throw DbError("Could not write " + path.toStdString() + ": " + file_.errorString().toStdString());
}

void ZipWriter::put(const QByteArray& bytes) {
    if (file_.write(bytes) != bytes.size()) throw DbError("Could not write " + file_.fileName().toStdString() + ": " + file_.errorString().toStdString());
}

void ZipWriter::add(const QString& name, const QByteArray& content) {
    constexpr qint64 most = std::numeric_limits<quint32>::max();
    if (content.size() >= most / 2 || file_.pos() + content.size() >= most || entries_.size() >= 65535) throw DbError("The files are too many or too large for one package.");
    QByteArray packed(static_cast<qsizetype>(compressBound(static_cast<uLong>(content.size()))) + 16, Qt::Uninitialized);
    z_stream z{};
    if (deflateInit2(&z, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) throw DbError("The files could not be packed.");
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(content.constData()));
    z.avail_in = static_cast<uInt>(content.size());
    z.next_out = reinterpret_cast<Bytef*>(packed.data());
    z.avail_out = static_cast<uInt>(packed.size());
    const int rc = deflate(&z, Z_FINISH);
    packed.truncate(static_cast<qsizetype>(z.total_out));
    deflateEnd(&z);
    const bool smaller = rc == Z_STREAM_END && packed.size() < content.size();
    const QByteArray& body = smaller ? packed : content;
    const Entry e{name.toUtf8(), checksum(content), static_cast<quint32>(body.size()), static_cast<quint32>(content.size()), static_cast<quint32>(file_.pos()), static_cast<quint16>(smaller ? 8 : 0)};
    // The flag 0x800: names are UTF-8. The date is always 1980-01-01, so the same content gives the same file
    put(numbers({{kLocal, 4}, {20, 2}, {0x800, 2}, {e.method, 2}, {0, 2}, {0x21, 2}, {e.crc, 4}, {e.packed, 4}, {e.size, 4}, {static_cast<quint32>(e.name.size()), 2}, {0, 2}}) + e.name);
    put(body);
    entries_.push_back(e);
}

void ZipWriter::finish() {
    const qint64 start = file_.pos();
    for (const Entry& e : entries_)
        put(numbers({{kCentral, 4}, {20, 2}, {20, 2}, {0x800, 2}, {e.method, 2}, {0, 2}, {0x21, 2}, {e.crc, 4}, {e.packed, 4}, {e.size, 4}, {static_cast<quint32>(e.name.size()), 2},
                     {0, 2}, {0, 2}, {0, 2}, {0, 2}, {0, 4}, {e.at, 4}}) + e.name);
    const auto count = static_cast<quint32>(entries_.size());
    put(numbers({{kEnd, 4}, {0, 2}, {0, 2}, {count, 2}, {count, 2}, {static_cast<quint32>(file_.pos() - start), 4}, {static_cast<quint32>(start), 4}, {0, 2}}));
    if (!file_.flush()) throw DbError("Could not write " + file_.fileName().toStdString() + ": " + file_.errorString().toStdString());
    file_.close();
}

bool ZipReader::is_zip(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) && f.read(4) == QByteArray("PK\x03\x04", 4);
}

ZipReader::ZipReader(const QString& path) : file_(std::make_unique<QFile>(path)) {
    if (!file_->open(QIODevice::ReadOnly)) throw DbError("Could not open " + path.toStdString() + ": " + file_->errorString().toStdString());
    // The end of the list is at the end of the file, before a remark of up to 64 KB
    const qint64 tail_at = std::max<qint64>(0, file_->size() - 65557);
    file_->seek(tail_at);
    const QByteArray tail = file_->readAll();
    const qsizetype end = tail.lastIndexOf(numbers({{kEnd, 4}}));
    if (end < 0) throw DbError(path.toStdString() + " is not a complete .zip file.");
    const quint32 count = number(tail, end + 10, 2), size = number(tail, end + 12, 4), at = number(tail, end + 16, 4);
    if (static_cast<qint64>(at) + size > file_->size()) throw DbError("The .zip file is damaged.");
    file_->seek(at);
    const QByteArray list = file_->read(size);
    qsizetype p = 0;
    for (quint32 i = 0; i < count; ++i) {
        if (number(list, p, 4) != kCentral) throw DbError("The .zip file is damaged.");
        Place place;
        const quint32 flags = number(list, p + 8, 2);
        place.method = static_cast<quint16>(number(list, p + 10, 2));
        place.crc = number(list, p + 16, 4);
        place.packed = number(list, p + 20, 4);
        place.size = number(list, p + 24, 4);
        const quint32 name = number(list, p + 28, 2), extra = number(list, p + 30, 2), remark = number(list, p + 32, 2);
        place.at = number(list, p + 42, 4);
        if (p + 46 + name > list.size()) throw DbError("The .zip file is damaged.");
        const QString called = QString::fromUtf8(list.mid(p + 46, name)).replace('\\', '/');
        p += 46 + name + extra + remark;
        if (called.endsWith('/')) continue;
        if (flags & 1) throw DbError("The .zip file is encrypted.");
        if (has(called)) throw DbError("The .zip file has two files called " + called.toStdString() + ".");
        shown_.push_back({called, place.size});
        places_.push_back(place);
    }
}

bool ZipReader::has(const QString& name) const {
    return std::any_of(shown_.begin(), shown_.end(), [&](const Entry& e) { return e.name == name; });
}

QByteArray ZipReader::read(const QString& name) const {
    const auto it = std::find_if(shown_.begin(), shown_.end(), [&](const Entry& e) { return e.name == name; });
    if (it == shown_.end()) throw DbError("There is no " + name.toStdString() + " in the package.");
    const Place& p = places_[static_cast<size_t>(it - shown_.begin())];
    file_->seek(p.at);
    const QByteArray head = file_->read(30);
    if (number(head, 0, 4) != kLocal) throw DbError("The .zip file is damaged.");
    file_->seek(static_cast<qint64>(p.at) + 30 + number(head, 26, 2) + number(head, 28, 2));
    const QByteArray packed = file_->read(p.packed);
    if (packed.size() != static_cast<qsizetype>(p.packed)) throw DbError("The .zip file is damaged.");
    QByteArray out;
    if (p.method == 0) {
        out = packed;
    } else if (p.method == 8) {
        // Deflate packs at most 1032 to 1: a larger size is a trick
        if (p.size / 1032 > p.packed) throw DbError("The .zip file is damaged.");
        out.resize(static_cast<qsizetype>(p.size));
        z_stream z{};
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) throw DbError("The package could not be unpacked.");
        z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(packed.constData()));
        z.avail_in = static_cast<uInt>(packed.size());
        z.next_out = reinterpret_cast<Bytef*>(out.data());
        z.avail_out = static_cast<uInt>(out.size());
        const int rc = inflate(&z, Z_FINISH);
        const bool whole = rc == Z_STREAM_END && z.total_out == p.size;
        inflateEnd(&z);
        if (!whole) throw DbError(name.toStdString() + " in the package is damaged.");
    } else {
        throw DbError(name.toStdString() + " is packed in a way this program does not know.");
    }
    if (out.size() != static_cast<qsizetype>(p.size) || checksum(out) != p.crc) throw DbError(name.toStdString() + " in the package is damaged.");
    return out;
}

} // namespace cdclient_manager
