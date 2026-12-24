#include "compare.h"
#include "editor.h"

#include <QStringDecoder>
#include <QTemporaryDir>
#include <map>

namespace resource_manager {

namespace {

std::string literal(const QVariant& v) {
    switch (v.typeId()) {
        case QMetaType::UnknownType: return "NULL";
        case QMetaType::LongLong: return QString::number(v.toLongLong()).toStdString();
        case QMetaType::Double: {
            QString text = QString::number(v.toDouble(), 'g', 17);
            if (!text.contains('.') && !text.contains('e')) text += ".0";
            return text.toStdString();
        }
        case QMetaType::QByteArray: return "X'" + v.toByteArray().toHex().toStdString() + "'";
        default: return "'" + v.toString().replace("'", "''").toStdString() + "'";
    }
}

bool unique(DbManager& db, const std::string& table, const std::string& column) {
    return db.first("SELECT COUNT(*) = COUNT(DISTINCT " + column + ") FROM " + table + ";").toBool();
}

struct Counted { RowValues row; qlonglong count; };

} // namespace

std::vector<TableDiff> compare(DbManager& db, const std::string& before_path) {
    std::vector<std::string> before_tables;
    {
        DbManager before;
        before.open(before_path, false);
        if (before.is_1252() != db.is_1252())
            throw DbError("One of the databases stores text in Windows-1252 and the other in UTF-8, so every special "
                          "letter would show up as a change. Compare databases made by the same converter.");
        before_tables = before.table_names();
    }
    db.run("ATTACH DATABASE ? AS before_;", {QString::fromStdString(before_path)});
    struct Detach { DbManager& db; ~Detach() { try { db.exec("DETACH DATABASE before_;"); } catch (...) {} } } detach{db};

    std::vector<TableDiff> out;
    const auto now_tables = db.table_names();
    auto has = [](const std::vector<std::string>& all, const std::string& name) {
        return std::find(all.begin(), all.end(), name) != all.end();
    };
    for (const auto& name : before_tables)
        if (!has(now_tables, name) && !name.starts_with("_")) out.push_back({name, "", {}, {}, {}, "The table was removed."});

    for (const auto& name : now_tables) {
        if (name == "_schema_patches" || name == "_patch_log" || name == "_mods" || name.starts_with("sqlite_")) continue;
        TableDiff diff;
        diff.table = name;
        if (!has(before_tables, name)) {
            diff.note = "The table is new.";
            out.push_back(diff);
            continue;
        }
        const std::string now = "main." + DbManager::quoted(name), before = "before_." + DbManager::quoted(name);
        const auto columns = db.column_names(name);
        std::vector<std::string> old_columns;
        db.query("PRAGMA before_.table_info(" + DbManager::quoted(name) + ");", [&](sqlite3_stmt* s) {
            old_columns.emplace_back(reinterpret_cast<const char*>(sqlite3_column_text(s, 1)));
        });
        if (columns != old_columns) {
            diff.note = "The columns are different.";
            out.push_back(diff);
            continue;
        }
        std::string list;
        for (const auto& c : columns) list += (list.empty() ? "" : ", ") + DbManager::quoted(c);
        // With their number, since a table may hold the same row twice.
        auto only_in = [&](const std::string& a, const std::string& b) {
            std::vector<Counted> rows;
            const std::string counted = "SELECT " + list + ", COUNT(*) FROM %s GROUP BY " + list;
            auto from = [&](const std::string& t) { std::string q = counted; return q.replace(q.find("%s"), 2, t); };
            db.query(from(a) + " EXCEPT " + from(b) + ";", [&](sqlite3_stmt* s) {
                Counted c;
                for (size_t i = 0; i < columns.size(); ++i) c.row.emplace_back(columns[i], db.value(s, static_cast<int>(i)));
                c.count = sqlite3_column_int64(s, static_cast<int>(columns.size()));
                rows.push_back(std::move(c));
            });
            return rows;
        };
        auto added = only_in(now, before), removed = only_in(before, now);
        if (added.empty() && removed.empty()) continue;
        // The same row on both sides: only the number of copies changed.
        for (auto& a : added)
            for (auto& r : removed)
                if (a.count && r.count && a.row == r.row) {
                    const qlonglong same = std::min(a.count, r.count);
                    a.count -= same;
                    r.count -= same;
                }
        const std::string key = DbManager::quoted(columns.front());
        if (unique(db, now, key) && unique(db, before, key)) {
            diff.key = columns.front();
            std::map<QString, Counted*> old;
            for (auto& r : removed) old[DbManager::display(r.row.front().second)] = &r;
            for (auto& a : added) {
                const auto it = a.row.front().second.isValid() ? old.find(DbManager::display(a.row.front().second)) : old.end();
                if (it == old.end()) continue;
                RowEdit edit{a.row.front().second, {}};
                for (size_t i = 0; i < columns.size(); ++i)
                    if (a.row[i].second != it->second->row[i].second)
                        edit.cells.push_back({columns[i], it->second->row[i].second, a.row[i].second});
                diff.edited.push_back(std::move(edit));
                a.count = it->second->count = 0;
            }
        }
        for (const auto& a : added) diff.added.insert(diff.added.end(), static_cast<size_t>(a.count), a.row);
        for (const auto& r : removed) diff.removed.insert(diff.removed.end(), static_cast<size_t>(r.count), r.row);
        out.push_back(std::move(diff));
    }
    return out;
}

std::string diff_sql(const std::vector<TableDiff>& diffs) {
    std::string out = "BEGIN;\n";
    for (const TableDiff& d : diffs) {
        const std::string table = DbManager::quoted(d.table);
        if (!d.note.empty()) {
            out += "-- " + d.table + ": " + d.note + " Not included.\n";
            continue;
        }
        for (const RowValues& row : d.removed) {
            std::string where;
            if (!d.key.empty() && row.front().second.isValid()) {
                where = DbManager::quoted(d.key) + " = " + literal(row.front().second);
            } else {
                for (const auto& [name, value] : row)
                    where += (where.empty() ? "" : " AND ") + DbManager::quoted(name) + (value.isValid() ? " = " + literal(value) : " IS NULL");
                // One of possibly several equal rows
                where = "rowid = (SELECT rowid FROM " + table + " WHERE " + where + " LIMIT 1)";
            }
            out += "DELETE FROM " + table + " WHERE " + where + ";\n";
        }
        for (const RowEdit& e : d.edited) {
            std::string set;
            for (const auto& c : e.cells) set += (set.empty() ? "" : ", ") + DbManager::quoted(c.column) + " = " + literal(c.after);
            out += "UPDATE " + table + " SET " + set + " WHERE " + DbManager::quoted(d.key) + " = " + literal(e.key) + ";\n";
        }
        for (const RowValues& row : d.added) {
            std::string names, values;
            for (const auto& [name, value] : row) {
                names += (names.empty() ? "" : ", ") + DbManager::quoted(name);
                values += (values.empty() ? "" : ", ") + literal(value);
            }
            out += "INSERT INTO " + table + " (" + names + ") VALUES (" + values + ");\n";
        }
    }
    return out + "COMMIT;\n";
}

void apply(Batch& batch, const std::vector<TableDiff>& diffs) {
    for (const TableDiff& d : diffs) {
        if (!d.note.empty()) throw DbError(d.table + ": " + d.note + " Only rows can be changed here.");
        const std::string from = "SELECT rowid FROM " + DbManager::quoted(d.table) + " WHERE ";
        auto find = [&](const std::string& where, const std::vector<QVariant>& values) {
            const QVariant rowid = batch.db.first(from + where + " LIMIT 1;", values);
            if (!rowid.isValid()) throw DbError("A row to change is not in " + d.table + ".");
            return rowid.toLongLong();
        };
        for (const RowValues& row : d.removed) {
            std::string where;
            std::vector<QVariant> values;
            for (const auto& [name, value] : row) {
                where += (where.empty() ? "" : " AND ") + DbManager::quoted(name) + " IS ?";
                values.push_back(value);
            }
            batch.remove(d.table, find(where, values));
        }
        for (const RowEdit& e : d.edited) {
            const int64_t rowid = find(DbManager::quoted(d.key) + " IS ?", {e.key});
            for (const auto& c : e.cells) batch.set(d.table, rowid, c.column, c.after);
        }
        for (const RowValues& row : d.added) batch.insert(d.table, row);
    }
}

std::vector<TableDiff> preview_sql(DbManager& db, const QByteArray& script) {
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder(script);
    if (decoder.hasError()) throw DbError("The SQL file is not UTF-8.");
    QTemporaryDir dir;
    const std::string copy = dir.filePath("preview.sqlite").toStdString();
    db.copy_to(copy);
    DbManager changed;
    changed.open(copy, /*working=*/false);
    changed.exec(db.encoded(text));
    if (!sqlite3_get_autocommit(changed.handle())) changed.commit();  // a script without its COMMIT
    return compare(changed, db.path());
}

} // namespace resource_manager
