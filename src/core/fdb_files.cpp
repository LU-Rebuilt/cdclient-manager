#include "fdb_files.h"

#include "netdevil/database/fdb/fdb_reader.h"
#include "netdevil/database/fdb/fdb_writer.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>

namespace resource_manager {

static void convert(const std::string& fdb_path, const std::string& sqlite_path, bool utf8_text) {
    QFile in(QString::fromStdString(fdb_path));
    if (!in.open(QIODevice::ReadOnly)) throw DbError("Could not open " + fdb_path);
    const QByteArray data = in.readAll();
    try {
        lu::assets::fdb_to_sqlite_direct({reinterpret_cast<const uint8_t*>(data.constData()), static_cast<size_t>(data.size())},
                                         sqlite_path, utf8_text);
    } catch (const std::exception& e) {
        throw DbError(e.what());
    }
}

void fdb_to_sqlite(const std::string& fdb_path, const std::string& sqlite_path) { convert(fdb_path, sqlite_path, false); }

void write_sqlite(DbManager& db, const std::string& path) {
    const QString to = QString::fromStdString(path);
    if (db.is_open() && QFileInfo(to) == QFileInfo(QString::fromStdString(db.path()))) throw DbError("That file is open. Choose another name.");
    QTemporaryDir dir;
    const std::string fdb = dir.filePath("export.fdb").toStdString();
    write_fdb(db, fdb);
    const QString part = to + ".part";
    QFile::remove(part);
    try {
        convert(fdb, part.toStdString(), true);
    } catch (const DbError&) {
        QFile::remove(part);
        throw;
    }
    if (QFile::exists(to) && !QFile::remove(to)) throw DbError("Could not replace " + path);
    if (!QFile::rename(part, to)) throw DbError("Could not write " + path);
}

void write_fdb(DbManager& db, const std::string& fdb_path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("export.sqlite").toStdString();
    db.copy_to(copy);
    {
        DbManager c;
        c.open(copy, /*working=*/false);
        std::vector<std::string> own;
        for (const auto& name : c.table_names())
            if (name == "_schema_patches" || name == "_patch_log" || name == "_mods") own.push_back(name);
        c.exec("PRAGMA foreign_keys = OFF;");
        for (const auto& name : own) c.exec("DROP TABLE " + DbManager::quoted(name) + ";");
    }
    std::vector<uint8_t> bytes;
    try {
        auto tables = lu::assets::fdb_tables_from_sqlite(copy);
        if (!db.is_1252()) {
            for (auto& table : tables)
                for (auto& row : table.rows)
                    for (auto& field : row.fields)
                        if (auto* text = std::get_if<std::string>(&field)) {
                            try {
                                *text = DbManager::to_1252(QString::fromStdString(*text)).toStdString();
                            } catch (const DbError& e) {
                                throw DbError(table.name + ": " + e.what() + " Text: " + *text);
                            }
                        }
        }
        bytes = lu::assets::fdb_write(tables);
    } catch (const DbError&) {
        throw;
    } catch (const std::exception& e) {
        throw DbError(e.what());
    }
    // Replaces the old file only once the new one is complete.
    QSaveFile out(QString::fromStdString(fdb_path));
    if (!out.open(QIODevice::WriteOnly) ||
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size())) != static_cast<qint64>(bytes.size()) ||
        !out.commit())
        throw DbError("Could not write " + fdb_path + ": " + out.errorString().toStdString());
}

} // namespace resource_manager
