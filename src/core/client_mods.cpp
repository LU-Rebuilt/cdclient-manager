#include "client_mods.h"
#include "db_manager.h"
#include "zip_file.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>

namespace resource_manager {

namespace {

QString hash_of(const QByteArray& b) { return QString::fromLatin1(QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex()); }

QByteArray content(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) throw DbError("Could not read " + path.toStdString() + ": " + f.errorString().toStdString());
    return f.readAll();
}

QString hash_of_file(const QString& path) { return QFileInfo(path).isFile() ? hash_of(content(path)) : QString(); }

// Beside the file and then over it: it is never half written, and other names of the old file
// (hard links) keep the old content.
void write(const QString& path, const QByteArray& bytes) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) throw DbError("Could not make the folder of " + path.toStdString() + ".");
    const QString part = path + ".part";
    QFile::remove(part);
    {
        QFile f(part);
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.flush()) {
            const std::string why = f.errorString().toStdString();
            f.close();
            QFile::remove(part);
            throw DbError("Could not write " + path.toStdString() + ": " + why);
        }
    }
    if (QFileInfo::exists(path)) {
        QFile::setPermissions(path, QFile::permissions(path) | QFile::WriteOwner | QFile::WriteUser);  // Windows does not remove a read-only file
        if (!QFile::remove(path)) {
            QFile::remove(part);
            throw DbError("Could not replace " + path.toStdString() + ". Is the game or another program using it?");
        }
    }
    if (!QFile::rename(part, path)) throw DbError("Could not rename " + part.toStdString() + ".");
}

void remove_file(const QString& path) {
    if (!QFileInfo::exists(path)) return;
    QFile::setPermissions(path, QFile::permissions(path) | QFile::WriteOwner | QFile::WriteUser);
    if (!QFile::remove(path)) throw DbError("Could not remove " + path.toStdString() + ". Is the game or another program using it?");
}

// Folders that are empty now, up to `top`.
void remove_empty(QString folder, const QString& top) {
    while (folder.startsWith(top + "/") && QDir(folder).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
        if (!QDir().rmdir(folder)) return;
        folder = QFileInfo(folder).absolutePath();
    }
}

} // namespace

QString allowed_file(const QString& name, QString* why) {
    auto no = [&](const QString& text) {
        if (why) *why = QString("%1: %2").arg(name, text);
        return QString();
    };
    QString path = name;
    path.replace('\\', '/');
    const QStringList parts = path.split('/');
    if (parts.size() < 2 || parts.first().compare("res", Qt::CaseInsensitive) != 0) return no("only files below res/ can be installed");
    static const QStringList devices = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
                                        "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    for (const QString& part : parts) {
        if (part.isEmpty() || part == "." || part == ".." || part.endsWith('.') || part.endsWith(' ') || part.startsWith(' ')) return no("not a path inside the client");
        if (devices.contains(part.section('.', 0, 0).trimmed().toLower())) return no("not a file name on Windows");
        for (const QChar c : part)
            if (c < ' ' || QString("<>:\"|?*").contains(c)) return no("not a file name on Windows");
    }
    static const QStringList programs = {"exe", "dll", "com", "bat", "cmd", "scr", "pif", "msi", "msp", "ps1", "psm1", "vbs", "vbe", "js", "jse", "wsf", "wsh", "hta", "cpl", "sys", "lnk", "url", "jar", "reg", "inf", "asi"};
    if (programs.contains(parts.last().section('.', -1).toLower())) return no("programs are not installed");
    if (parts.size() == 2 && parts.last().startsWith("cdclient.", Qt::CaseInsensitive)) return no("the database is merged, not replaced");
    return "res/" + parts.mid(1).join('/');
}

ClientMods::ClientMods(const QString& client) : client_(QDir(client).absolutePath()) {
    if (!QFileInfo(client_ + "/res").isDir()) throw DbError("There is no res folder in " + client_.toStdString() + ".");
    load();
}

QString ClientMods::stored(const QString& id, const QString& path) const { return client_ + "/client_mods/files/" + id + "/" + path; }
QString ClientMods::original(const QString& path) const { return client_ + "/client_mods/original/" + path.toLower(); }

QString ClientMods::inside(const QString& path) const {
    QString at = client_;
    const QStringList parts = path.split('/');
    for (qsizetype i = 0; i < parts.size(); ++i) {
        // As it is spelled there. On Windows and macOS a file exists under any case, so asking
        // whether it does would not tell, and it would come back under another name
        QString name;
        for (const QString& e : QDir(at).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden)) {
            if (e.compare(parts[i], Qt::CaseInsensitive) == 0 && name != parts[i]) name = e;  // the exact one, if both are there
        }
        if (name.isEmpty()) return at + "/" + parts.mid(i).join('/');  // new from here on
        const QString next = at + "/" + name;
        // A link could lead out of the client
        if (i + 1 < parts.size() && QFileInfo(next).isSymLink() && !QFileInfo(next).canonicalFilePath().startsWith(QFileInfo(client_).canonicalFilePath() + "/"))
            throw DbError(next.toStdString() + " leads out of the client.");
        at = next;
    }
    return at;
}

const ClientMods::Mod* ClientMods::owner(const QString& path, const QString& without) const {
    for (auto m = mods_.rbegin(); m != mods_.rend(); ++m)
        if (m->id != without)
            for (auto f = m->files.begin(); f != m->files.end(); ++f)
                if (f.key().compare(path, Qt::CaseInsensitive) == 0) return &*m;
    return nullptr;
}

void ClientMods::load() {
    mods_.clear();
    before_.clear();
    const QString path = client_ + "/client_mods/state.json";
    if (!QFileInfo::exists(path)) return;
    const QJsonObject root = QJsonDocument::fromJson(content(path)).object();
    if (root["format"].toString() != "client-mods" || root["format_version"].toInt() != 1) throw DbError(path.toStdString() + " cannot be read, so nothing is installed or removed.");
    for (const QJsonValue& v : root["mods"].toArray()) {
        const QJsonObject o = v.toObject();
        Mod m{o["id"].toString(), o["name"].toString(), o["version"].toString(), o["author"].toString(), {}};
        const QJsonObject files = o["files"].toObject();
        for (auto f = files.begin(); f != files.end(); ++f) {
            if (allowed_file(f.key()) != f.key()) throw DbError(path.toStdString() + " names a file outside the client.");
            m.files[f.key()] = f.value().toString();
        }
        if (m.id.isEmpty() || m.id.contains('/') || m.id.contains('\\') || m.id.contains("..")) throw DbError(path.toStdString() + " cannot be read, so nothing is installed or removed.");
        mods_.push_back(std::move(m));
    }
    const QJsonObject before = root["before"].toObject();
    for (auto b = before.begin(); b != before.end(); ++b) before_[b.key()] = {!b.value().isNull(), b.value().toString()};
}

void ClientMods::save() const {
    QJsonArray mods;
    for (const Mod& m : mods_) {
        QJsonObject files;
        for (auto f = m.files.begin(); f != m.files.end(); ++f) files[f.key()] = f.value();
        mods.append(QJsonObject{{"id", m.id}, {"name", m.name}, {"version", m.version}, {"author", m.author}, {"files", files}});
    }
    QJsonObject before;
    for (auto b = before_.begin(); b != before_.end(); ++b) before[b.key()] = b->there ? QJsonValue(b->actual) : QJsonValue(QJsonValue::Null);
    write(client_ + "/client_mods/state.json", QJsonDocument(QJsonObject{{"format", "client-mods"}, {"format_version", 1}, {"mods", mods}, {"before", before}}).toJson());
}

ClientMods::Plan ClientMods::plan(const ZipReader& zip, const QStringList& files) const {
    Plan out;
    for (const QString& name : files) {
        const QString path = allowed_file(name), at = inside(path);
        const Mod* m = owner(path);
        if (!QFileInfo::exists(at)) out.fresh << path;
        else if (hash_of_file(at) == hash_of(zip.read(name))) out.same << path;
        else if (m) out.over.emplace_back(path, m->name);
        else out.replaces << path;
    }
    return out;
}

void ClientMods::install(const Mod& about, const ZipReader& zip, const QStringList& names) {
    // All checks and all reading first: from there on only the disk can fail
    Mod mod = about;
    mod.id = QString::number(QDateTime::currentMSecsSinceEpoch(), 36);
    while (std::any_of(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.id == mod.id; })) mod.id += 'x';
    mod.files.clear();
    QStringList seen;
    for (const QString& name : names) {
        QString why;
        const QString path = allowed_file(name, &why);
        if (path.isEmpty()) throw DbError(why.toStdString());
        if (seen.contains(path.toLower())) throw DbError("The package has two files for " + path.toStdString() + ".");
        seen << path.toLower();
        const QString at = inside(path);
        if (QFileInfo(at).isDir()) throw DbError(path.toStdString() + " is a folder in the client.");
        mod.files[path] = hash_of(zip.read(name));
    }
    if (mod.files.isEmpty()) throw DbError("The package has no files.");
    const auto old = std::find_if(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.name.compare(mod.name, Qt::CaseInsensitive) == 0; });
    const QString replaced = old == mods_.end() ? QString() : old->id;

    const auto mods_before = mods_;
    const auto before_before = before_;
    try {
        for (const QString& name : names) write(stored(mod.id, allowed_file(name)), zip.read(name));
        for (auto f = mod.files.begin(); f != mod.files.end(); ++f) {
            const QString key = f.key().toLower();
            if (before_.contains(key)) continue;
            const QString at = inside(f.key());
            Before b;
            if (QFileInfo(at).isFile()) {
                const QByteArray own = content(at);
                write(original(key), own);
                if (hash_of_file(original(key)) != hash_of(own)) throw DbError("The backup of " + at.toStdString() + " is not the same as the file.");
                b = {true, at.mid(client_.size() + 1)};
            }
            before_[key] = b;
        }
        mods_.push_back(mod);
        save();  // before the first change, so that even after a crash it can be taken out
        for (auto f = mod.files.begin(); f != mod.files.end(); ++f) write(inside(f.key()), content(stored(mod.id, f.key())));
    } catch (const DbError&) {
        const std::string why = [] { try { throw; } catch (const DbError& e) { return std::string(e.what()); } }();
        if (mods_.size() > mods_before.size()) {
            try { remove(mod.id); } catch (const DbError& e) { throw DbError(why + "\nIt could not be taken back completely either: " + e.what()); }
        } else {
            QDir(client_ + "/client_mods/files/" + mod.id).removeRecursively();
            for (auto b = before_.begin(); b != before_.end(); ++b)
                if (!before_before.contains(b.key())) QFile::remove(original(b.key()));
            before_ = before_before;
        }
        throw DbError(why + "\nNothing was installed.");
    }
    if (!replaced.isEmpty()) remove(replaced);
}

QStringList ClientMods::remove(QString id) {
    const auto it = std::find_if(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.id == id; });
    if (it == mods_.end()) throw DbError("That mod is not installed.");
    const Mod mod = *it;
    QStringList aside;
    for (auto f = mod.files.begin(); f != mod.files.end(); ++f) {
        const Mod* now = owner(f.key());
        if (!now || now->id != id) continue;  // another mod is on top, so nothing changes in the client
        const QString at = inside(f.key()), key = f.key().toLower();
        if (const QString is = hash_of_file(at); !is.isEmpty() && is != f.value()) {
            const Before b = before_.value(key);
            const bool untouched = b.there && is == hash_of_file(original(key));  // it never got there, or was put back by hand
            if (!untouched) {
                write(client_ + "/client_mods/changed/" + f.key(), content(at));
                aside << f.key();
            }
        }
        if (const Mod* below = owner(f.key(), id)) {
            for (auto g = below->files.begin(); g != below->files.end(); ++g)
                if (g.key().compare(f.key(), Qt::CaseInsensitive) == 0) write(at, content(stored(below->id, g.key())));
        } else if (const Before b = before_.value(key); b.there) {
            write(client_ + "/" + b.actual, content(original(key)));
        } else {
            remove_file(at);
            remove_empty(QFileInfo(at).absolutePath(), client_ + "/res");
        }
    }
    mods_.erase(std::find_if(mods_.begin(), mods_.end(), [&](const Mod& m) { return m.id == id; }));
    QStringList done;
    for (auto b = before_.begin(); b != before_.end(); ++b)
        if (!owner(b.key())) done << b.key();
    for (const QString& key : done) before_.remove(key);
    save();
    // Only now, when nothing refers to them any more
    for (const QString& key : done) {
        QFile::remove(original(key));
        remove_empty(QFileInfo(original(key)).absolutePath(), client_ + "/client_mods");
    }
    QDir(client_ + "/client_mods/files/" + id).removeRecursively();
    return aside;
}

QStringList ClientMods::altered() const {
    QStringList out;
    for (const Mod& m : mods_)
        for (auto f = m.files.begin(); f != m.files.end(); ++f)
            if (owner(f.key())->id == m.id && hash_of_file(inside(f.key())) != f.value()) out << f.key();
    return out;
}

} // namespace resource_manager
