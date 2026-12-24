#include "db_mods.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace resource_manager {

namespace {
using Kind = MergeItem::Kind;

QString qt(const std::string& s) { return QString::fromStdString(s); }

std::optional<int64_t> find_row(DbManager& db, const std::string& table, const RowValues& key) {
    if (!db.has_table(table)) return std::nullopt;
    const auto columns = db.column_names(table);
    std::string where;
    std::vector<QVariant> values;
    for (const auto& [name, value] : key) {
        if (std::find(columns.begin(), columns.end(), name) == columns.end()) return std::nullopt;
        where += (where.empty() ? " WHERE " : " AND ") + DbManager::quoted(name) + " IS ?";
        values.push_back(value);
    }
    const QVariant row = db.first("SELECT rowid FROM " + DbManager::quoted(table) + where + " LIMIT 1;", values);
    return row.isValid() ? std::optional<int64_t>(row.toLongLong()) : std::nullopt;
}

QVariant cell(DbManager& db, const std::string& table, int64_t row, const std::string& column) {
    return db.first("SELECT " + DbManager::quoted(column) + " FROM " + DbManager::quoted(table) + " WHERE rowid=?;", {static_cast<qlonglong>(row)});
}

QString key_text(const RowValues& key) {
    QString out;
    for (const auto& [name, value] : key) out += (out.isEmpty() ? "" : ", ") + QString("%1 %2").arg(qt(name), DbManager::display(value));
    return out;
}

bool same_key(const RowValues& a, const RowValues& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& x, const auto& y) { return x.first == y.first && same_value(x.second, y.second); });
}
bool same_row(const ModPackage::RowChange& a, const ModPackage::RowChange& b) { return a.table == b.table && same_key(a.key, b.key); }

QVariant text_now(const LocaleFile& locale, const QString& phrase, const QString& language) {
    const QString t = locale.text(phrase, language);
    return t.isNull() ? QVariant() : QVariant(t);
}

QString numbers_json(const std::map<std::string, std::map<qlonglong, qlonglong>>& all) {
    QJsonObject out;
    for (const auto& [table, map] : all) {
        QJsonObject o;
        for (const auto& [from, to] : map) o[QString::number(from)] = to;
        out[qt(table)] = o;
    }
    return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
}
} // namespace

void prepare_mods(DbManager& db) {
    db.exec("CREATE TABLE IF NOT EXISTS _mods (name TEXT, version TEXT, merged TEXT, package TEXT, numbers TEXT);");
}

std::vector<DbMod> db_mods(DbManager& db) {
    std::vector<DbMod> out;
    if (!db.is_open() || !db.has_table("_mods")) return out;
    db.query("SELECT rowid, merged, package, numbers FROM _mods ORDER BY rowid;", [&](sqlite3_stmt* s) {
        DbMod m;
        m.row = sqlite3_column_int64(s, 0);
        m.merged = db.text(s, 1);
        try {
            m.package = read_package(db.text(s, 2).toUtf8());
        } catch (const DbError&) {
            return;  // somebody edited it
        }
        const QJsonObject numbers = QJsonDocument::fromJson(db.text(s, 3).toUtf8()).object();
        for (auto t = numbers.begin(); t != numbers.end(); ++t) {
            const QJsonObject o = t.value().toObject();
            for (auto n = o.begin(); n != o.end(); ++n) m.numbers[t.key().toStdString()][n.key().toLongLong()] = n.value().toInteger();
        }
        out.push_back(std::move(m));
    });
    return out;
}

// JSON is stored with every letter beyond ASCII as \uXXXX: the database may hold Windows-1252.
static QString stored(const ModPackage& p) {
    const QString json = QString::fromUtf8(QJsonDocument::fromJson(write_package(p)).toJson(QJsonDocument::Compact));
    QString out;
    out.reserve(json.size());
    for (const QChar c : json) {
        if (c.unicode() < 0x80) out += c;
        else out += QString("\\u%1").arg(static_cast<int>(c.unicode()), 4, 16, QChar('0'));
    }
    return out;
}

void record_mods(Batch& batch, const std::vector<std::pair<ModPackage, Numbers>>& packages) {
    DbManager& db = batch.db;
    std::vector<ModPackage> done;
    for (const auto& [given, numbers] : packages) {
        ModPackage p = given;
        p.files.clear();
        p.refused.clear();
        // What was here before: from the database, or from one that goes in just before this one
        std::vector<ModPackage::RowChange> rows;
        for (ModPackage::RowChange r : p.rows) {
            if (!db.has_table(r.table)) continue;
            const auto columns = db.column_names(r.table);
            const auto known = [&](const std::string& c) { return std::find(columns.begin(), columns.end(), c) != columns.end(); };
            const auto row = find_row(db, r.table, r.key);
            const auto before_it = [&](Kind kind) -> const ModPackage::RowChange* {
                for (auto d = done.rbegin(); d != done.rend(); ++d)
                    for (const auto& x : d->rows) if (x.kind == kind && same_row(x, r)) return &x;
                return nullptr;
            };
            if (r.kind == Kind::Add) {
                if (row) continue;  // it was here already, so it is not this mod's
                std::erase_if(r.row, [&](const auto& c) { return !known(c.first); });
            } else if (r.kind == Kind::Remove) {
                if (!row) continue;
                r.row = db.row(r.table, *row);
            } else {
                std::erase_if(r.cells, [&](const auto& c) { return !known(c.column); });
                const auto* earlier = before_it(Kind::Edit);
                for (auto& c : r.cells) {
                    if (row) c.before = cell(db, r.table, *row, c.column);
                    if (earlier) for (const auto& e : earlier->cells) if (e.column == c.column) c.before = e.after;
                }
                if (!row || r.cells.empty()) continue;
            }
            rows.push_back(std::move(r));
        }
        p.rows = std::move(rows);
        if (batch.locale && batch.locale->is_loaded()) {
            for (auto& t : p.texts) {
                t.before = text_now(*batch.locale, t.phrase, t.language);
                for (const ModPackage& d : done) for (const auto& e : d.texts) if (e.phrase == t.phrase && e.language == t.language) t.before = e.after;
            }
        } else p.texts.clear();
        batch.insert("_mods", {{"name", p.name}, {"version", p.version}, {"merged", QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm")}, {"package", stored(p)}, {"numbers", numbers_json(numbers.all())}});
        done.push_back(std::move(p));
    }
}

TakenOut take_out(Batch& batch, const QString& name) {
    DbManager& db = batch.db;
    TakenOut out;
    std::vector<DbMod> mods = db_mods(db);
    const auto it = std::find_if(mods.begin(), mods.end(), [&](const DbMod& m) { return m.package.name == name; });
    if (it == mods.end()) return out;
    const DbMod mod = *it;
    mods.erase(it);
    std::set<int64_t> changed;  // other mods whose "before" is now another

    for (auto r = mod.package.rows.rbegin(); r != mod.package.rows.rend(); ++r) {
        const auto row = find_row(db, r->table, r->key);
        const QString what = qt(r->table) + " " + key_text(r->key);
        if (r->kind == Kind::Add) {
            // Two mods can bring the same thing
            const bool shared = std::any_of(mods.begin(), mods.end(), [&](const DbMod& m) { return std::any_of(m.package.rows.begin(), m.package.rows.end(), [&](const auto& x) { return x.kind == Kind::Add && same_row(x, *r); }); });
            if (!row || shared) continue;
            batch.remove(r->table, *row);
            ++out.rows;
        } else if (r->kind == Kind::Remove) {
            const bool shared = std::any_of(mods.begin(), mods.end(), [&](const DbMod& m) { return std::any_of(m.package.rows.begin(), m.package.rows.end(), [&](const auto& x) { return x.kind == Kind::Remove && same_row(x, *r); }); });
            if (row || shared) continue;
            batch.insert(r->table, r->row);
            ++out.rows;
        } else {
            bool touched = false;
            for (const auto& c : r->cells) {
                // One that came later was put on this one's value: under it is now what was before
                bool again = false;
                for (DbMod& m : mods)
                    for (auto& x : m.package.rows)
                        if (x.kind == Kind::Edit && same_row(x, *r))
                            for (auto& y : x.cells) {
                                if (y.column != c.column) continue;
                                if (m.row > mod.row && same_value(y.before, c.after)) { y.before = c.before; changed.insert(m.row); }
                                again |= same_value(y.after, c.after);  // wants the same value itself
                            }
                if (!row) continue;
                const QVariant now = cell(db, r->table, *row, c.column);
                if (same_value(now, c.after)) {
                    if (again || same_value(now, c.before)) continue;
                    batch.set(r->table, *row, c.column, c.before);
                    touched = true;
                } else if (!same_value(now, c.before)) {
                    out.kept << what + ": " + qt(c.column);
                }
            }
            out.rows += touched;
        }
    }
    if (batch.locale && batch.locale->is_loaded())
        for (const auto& t : mod.package.texts) {
            bool again = false;
            for (DbMod& m : mods)
                for (auto& x : m.package.texts) {
                    if (x.phrase != t.phrase || x.language != t.language) continue;
                    if (m.row > mod.row && same_value(x.before, t.after)) { x.before = t.before; changed.insert(m.row); }
                    again |= same_value(x.after, t.after);
                }
            const QVariant now = text_now(*batch.locale, t.phrase, t.language);
            if (same_value(now, t.after)) {
                if (again || same_value(now, t.before)) continue;
                batch.set_text(t.phrase, t.language, !t.before.isValid() ? QString() : t.before.toString().isEmpty() ? QString("") : t.before.toString());
                ++out.texts;
            } else if (!same_value(now, t.before)) {
                out.kept << t.phrase + " (" + t.language + ")";
            }
        }
    for (const DbMod& m : mods)
        if (changed.contains(m.row)) batch.set("_mods", m.row, "package", stored(m.package));
    batch.remove("_mods", mod.row);
    return out;
}

} // namespace resource_manager
