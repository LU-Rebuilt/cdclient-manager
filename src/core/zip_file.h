#pragma once
// zip_file.h — writes and reads ordinary .zip files (deflate, below 4 GB, no encryption).

#include <QByteArray>
#include <QFile>
#include <QString>
#include <memory>
#include <vector>

namespace resource_manager {

class ZipWriter {
public:
    explicit ZipWriter(const QString& path);  // throws DbError, as all of these
    void add(const QString& name, const QByteArray& content);
    void finish();  // without it the file is incomplete

private:
    struct Entry { QByteArray name; quint32 crc, packed, size, at; quint16 method; };
    void put(const QByteArray& bytes);
    QFile file_;
    std::vector<Entry> entries_;
};

class ZipReader {
public:
    struct Entry { QString name; qint64 size = 0; };

    static bool is_zip(const QString& path);
    explicit ZipReader(const QString& path);
    const std::vector<Entry>& entries() const { return shown_; }  // without folders
    bool has(const QString& name) const;
    QByteArray read(const QString& name) const;  // its checksum is checked

private:
    struct Place { quint32 crc = 0, packed = 0, size = 0, at = 0; quint16 method = 0; };
    std::unique_ptr<QFile> file_;
    std::vector<Entry> shown_;
    std::vector<Place> places_;
};

} // namespace resource_manager
