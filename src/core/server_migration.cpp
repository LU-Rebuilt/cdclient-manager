#include "server_migration.h"

#include <QDir>
#include <QFileInfo>

namespace cdclient_manager {

namespace {

// The server takes the game's Windows-1252 text for Latin-1, so what it has stored for the
// letters 0x80 to 0x9F is not the letter. Only of interest for finding a row by a text.
QString as_stored(const QString& text) {
    try {
        return QString::fromLatin1(DbManager::to_1252(text));
    } catch (const DbError&) {
        return text;  // other letters are only in rows that were added
    }
}

std::string literal(const QVariant& v, bool to_find = false) {
    if (!v.isValid()) return "NULL";
    if (v.typeId() == QMetaType::LongLong) return std::to_string(v.toLongLong());
    if (v.typeId() == QMetaType::Double) {
        // The server stores the game's 32-bit floats
        QString text = QString::number(static_cast<double>(static_cast<float>(v.toDouble())), 'g', 17);
        if (!text.contains('.') && !text.contains('e')) text += ".0";
        return text.toStdString();
    }
    if (v.typeId() != QMetaType::QString) throw DbError("A value is neither a number nor text, so it cannot be put in a migration.");
    std::vector<QString> parts;
    QString plain;
    auto end = [&] {
        if (!plain.isEmpty()) parts.push_back("'" + plain + "'");
        plain.clear();
    };
    for (const QChar c : to_find ? as_stored(v.toString()) : v.toString()) {
        if (c == ';' || c == '\n' || c == '\r' || c == QChar(0)) {
            end();
            parts.push_back(QString("char(%1)").arg(static_cast<int>(c.unicode())));
        } else {
            plain += c == '\'' ? QString("''") : QString(c);
        }
    }
    end();
    if (parts.empty()) return "''";
    if (parts.size() == 1) return parts.front().toStdString();
    QString joined;
    for (const QString& p : parts) joined += (joined.isEmpty() ? "" : " || ") + p;
    return ("(" + joined + ")").toStdString();
}

std::string where(const RowValues& key) {
    std::string out;
    for (const auto& [name, value] : key) out += (out.empty() ? " WHERE " : " AND ") + DbManager::quoted(name) + (value.isValid() ? " = " + literal(value, true) : " IS NULL");
    return out;
}

} // namespace

QByteArray write_migration(const ModPackage& package) {
    std::string out;
    for (const auto& r : package.rows) {
        const std::string table = DbManager::quoted(r.table), at = where(r.key);
        if (at.empty()) throw DbError("A change in " + r.table + " does not say which row it is for.");
        if (r.kind == MergeItem::Kind::Edit) {
            std::string set;
            for (const auto& c : r.cells) set += (set.empty() ? "" : ", ") + DbManager::quoted(c.column) + " = " + literal(c.after);
            out += "UPDATE " + table + " SET " + set + at + ";\n";
            continue;
        }
        // Also before adding: the server may have been set up with a cdclient.fdb that has the row
        out += "DELETE FROM " + table + at + ";\n";
        if (r.kind == MergeItem::Kind::Remove) continue;
        std::string names, values;
        for (const auto& [name, value] : r.row) {
            names += (names.empty() ? "" : ", ") + DbManager::quoted(name);
            values += (values.empty() ? "" : ", ") + literal(value);
        }
        out += "INSERT INTO " + table + " (" + names + ") VALUES (" + values + ");\n";
    }
    return QByteArray::fromStdString(out);
}

static std::optional<uint> number_of(const QString& file) {
    bool ok = false;
    const QString digits = file.section('_', 0, 0);
    const uint n = digits.toUInt(&ok);
    return ok && file.contains('_') && digits.at(0).isDigit() ? std::optional(n) : std::nullopt;
}

QString migration_problem(const QString& path) {
    const QFileInfo info(path);
    const auto number = number_of(info.fileName());
    if (!number || !info.fileName().endsWith(".sql")) return "The server only runs files named like 1000_my_mod.sql, with a number first.";
    for (const QString& other : info.dir().entryList(QDir::Files))
        if (other != info.fileName() && number_of(other) == number) return QString("%1 has the same number, and the server would run only one of them.").arg(other);
    return {};
}

int next_migration(const QString& folder) {
    uint next = 1000;
    if (!folder.isEmpty())
        for (const QString& file : QDir(folder).entryList(QDir::Files))
            if (const auto n = number_of(file); n && *n >= next && *n < 1000000000) next = *n + 1;
    return static_cast<int>(next);
}

} // namespace cdclient_manager
