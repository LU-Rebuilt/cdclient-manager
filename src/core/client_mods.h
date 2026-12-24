#pragma once
// client_mods.h — puts the files of mods into an unpacked client, and takes them out again.
//
// Beside res/ is a folder client_mods/:
//   state.json      which mods are installed, in their order, and what each file was before
//   original/       the client's own files that a mod replaced
//   files/<id>/     every mod's files, so that removing one can bring back the one below it
//   changed/        files that somebody changed after they were installed, put aside on removal
// Of several mods with the same file, the one installed last counts.

#include <QMap>
#include <QString>
#include <QStringList>
#include <vector>

namespace resource_manager {

class ZipReader;

// "res/mesh/x.nif" as it may be written into a client: only below res/, no "..", no names that
// mean something else to Windows, no programs, and not the database itself, which is merged.
// Empty: not allowed, and `why` says so.
QString allowed_file(const QString& name, QString* why = nullptr);

class ClientMods {
public:
    struct Mod {
        QString id, name, version, author;
        QMap<QString, QString> files;  // path to checksum
    };
    struct Plan {
        QStringList fresh, replaces, same;           // paths
        std::vector<std::pair<QString, QString>> over;  // a path and the mod it belongs to now
    };

    explicit ClientMods(const QString& client);  // the folder that has res/. Throws DbError.
    const std::vector<Mod>& mods() const { return mods_; }
    const QString& client() const { return client_; }

    // files: names in the zip that allowed_file() takes.
    Plan plan(const ZipReader& zip, const QStringList& files) const;
    // A mod of the same name is replaced. On failure everything is as before, and it throws.
    void install(const Mod& about, const ZipReader& zip, const QStringList& files);
    // Returns the files that had been changed by hand and were put aside.
    QStringList remove(QString id);  // a copy: it may come from mods(), which changes
    // Installed files that are not as they were installed: changed or gone.
    QStringList altered() const;

private:
    struct Before { bool there = false; QString actual; };  // the client's own file, as it is spelled there
    void load();
    void save() const;
    QString inside(const QString& path) const;    // in the client, whatever the case
    QString stored(const QString& id, const QString& path) const;
    QString original(const QString& path) const;
    const Mod* owner(const QString& path, const QString& without = {}) const;

    QString client_;
    std::vector<Mod> mods_;
    QMap<QString, Before> before_;  // by path in lower case
};

} // namespace resource_manager
