#include "package.h"
#include "locale_file.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace cdclient_manager {

namespace {

using Kind = MergeItem::Kind;

QString qt(const std::string& s) { return QString::fromStdString(s); }

bool has(const std::vector<std::string>& all, const std::string& name) { return std::find(all.begin(), all.end(), name) != all.end(); }

QJsonValue to_json(const QVariant& v) {
    if (!v.isValid()) return QJsonValue::Null;
    if (v.typeId() == QMetaType::LongLong) return QJsonValue(v.toLongLong());
    if (v.typeId() == QMetaType::Double) return QJsonValue(v.toDouble());
    if (v.typeId() == QMetaType::QString) return QJsonValue(v.toString());
    throw DbError("A value is neither a number nor text, so it cannot be put in a package.");
}
QVariant from_json(const QJsonValue& v) {
    if (v.isNull() || v.isUndefined()) return {};
    if (v.isString()) return v.toString().isEmpty() ? QVariant(QString("")) : QVariant(v.toString());
    if (!v.isDouble()) throw DbError("The package has a value that is neither a number nor text.");
    const QVariant number = v.toVariant();
    return number.typeId() == QMetaType::LongLong ? number : QVariant(number.toDouble());
}
QJsonObject to_json(const RowValues& row) {
    QJsonObject out;
    for (const auto& [name, value] : row) out[qt(name)] = to_json(value);
    return out;
}
RowValues row_of(const QJsonValue& v) {
    RowValues out;
    const QJsonObject o = v.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) out.emplace_back(it.key().toStdString(), from_json(it.value()));
    return out;
}

std::string where(const RowValues& key, std::vector<QVariant>& values) {
    std::string out;
    for (const auto& [name, value] : key) {
        out += (out.empty() ? " WHERE " : " AND ") + DbManager::quoted(name) + " IS ?";
        values.push_back(value);
    }
    return out;
}

void remove_row(DbManager& db, const std::string& table, const RowValues& key) {
    std::vector<QVariant> values;
    const std::string at = where(key, values);
    db.run("DELETE FROM " + DbManager::quoted(table) + at + ";", values);
}

void put_row(DbManager& db, const std::string& table, const RowValues& key, const RowValues& row) {
    remove_row(db, table, key);
    std::string names, marks;
    std::vector<QVariant> values;
    for (const auto& [name, value] : row) {
        names += (names.empty() ? "" : ", ") + DbManager::quoted(name);
        marks += marks.empty() ? "?" : ", ?";
        values.push_back(value);
    }
    db.run("INSERT INTO " + DbManager::quoted(table) + " (" + names + ") VALUES (" + marks + ");", values);
}

void set_cells(DbManager& db, const ModPackage::RowChange& c, bool after) {
    std::string list;
    std::vector<QVariant> values;
    for (const auto& cell : c.cells) {
        list += (list.empty() ? "" : ", ") + DbManager::quoted(cell.column) + "=?";
        values.push_back(after ? cell.after : cell.before);
    }
    const std::string at = where(c.key, values);
    db.run("UPDATE " + DbManager::quoted(c.table) + " SET " + list + at + ";", values);
}

} // namespace

ModPackage make_package(const std::string& before_path, const std::string& after_path, const QString& text_before, const QString& text_after) {
    DbManager before, after;
    before.open(before_path, false);
    after.open(after_path, false);
    LocaleFile text;
    const bool with_text = !text_before.isEmpty() && !text_after.isEmpty();
    if (with_text) text.load(text_before);
    // Seen from the older one, every difference is a change of the newer one
    const MergePlan plan = plan_merge(before, before_path, {{"after", after_path, with_text ? text_after : QString()}}, {}, with_text ? &text : nullptr, text_before);

    ModPackage out;
    for (const MergeItem& i : plan.items) {
        const MergeOption& o = i.options.front();
        if (i.table == kGameText) {
            out.texts.push_back({i.key.front().second.toString(), qt(i.column), i.base, o.value});
            continue;
        }
        if (i.kind == Kind::Edit) {
            if (out.rows.empty() || out.rows.back().kind != Kind::Edit || out.rows.back().table != i.table || out.rows.back().key != i.key)
                out.rows.push_back({Kind::Edit, i.table, i.key, {}, {}});
            out.rows.back().cells.push_back({i.column, i.base, o.value});
            continue;
        }
        ModPackage::RowChange change{i.kind, i.table, i.key, {}, o.row};
        if (i.kind == Kind::Remove) {
            std::vector<QVariant> values;
            const std::string at = where(i.key, values);
            change.row = before.row(i.table, before.first("SELECT rowid FROM " + DbManager::quoted(i.table) + at + " LIMIT 1;", values).toLongLong());
        }
        out.rows.push_back(std::move(change));
    }
    for (const auto& [table, column] : numbered_things()) {
        const auto old = numbers_of(before, table, column);
        for (qlonglong n : numbers_of(after, table, column))
            if (!old.contains(n)) out.new_numbers[table].insert(n);
    }
    return out;
}

QByteArray write_package(const ModPackage& p) {
    QJsonObject root{{"format", "cdclient-package"}, {"format_version", 1}, {"name", p.name}, {"version", p.version}, {"author", p.author}, {"about", p.about}};
    QJsonObject numbers, tables, texts;
    for (const auto& [table, all] : p.new_numbers) {
        QJsonArray list;
        for (qlonglong n : all) list.append(n);
        numbers[qt(table)] = list;
    }
    std::map<std::string, QJsonArray> rows;
    for (const auto& r : p.rows) {
        QJsonObject o{{"change", r.kind == Kind::Add ? "add" : r.kind == Kind::Edit ? "edit" : "remove"}, {"key", to_json(r.key)}};
        if (r.kind == Kind::Edit) {
            QJsonObject cells;
            for (const auto& c : r.cells) cells[qt(c.column)] = QJsonArray{to_json(c.before), to_json(c.after)};
            o["cells"] = cells;
        } else {
            o["row"] = to_json(r.row);
        }
        rows[r.table].append(o);
    }
    for (const auto& [table, list] : rows) tables[qt(table)] = list;
    std::map<QString, QJsonObject> phrases;
    for (const auto& t : p.texts) phrases[t.phrase][t.language] = QJsonArray{to_json(t.before), to_json(t.after)};
    for (const auto& [phrase, languages] : phrases) texts[phrase] = languages;
    root["new_numbers"] = numbers;
    root["tables"] = tables;
    root["text"] = texts;
    return QJsonDocument(root).toJson();
}

ModPackage read_package(const QByteArray& json) {
    QJsonParseError error;
    const QJsonObject root = QJsonDocument::fromJson(json, &error).object();
    if (error.error != QJsonParseError::NoError) throw DbError("The package cannot be read: " + error.errorString().toStdString());
    if (root["format"].toString() != "cdclient-package") throw DbError("That is not a CDClient package.");
    if (root["format_version"].toInt() != 1) throw DbError("The package was made by a newer version of this program.");
    ModPackage out{root["name"].toString(), root["version"].toString(), root["author"].toString(), root["about"].toString(), {}, {}, {}};
    auto pair = [](const QJsonValue& v) {
        const QJsonArray a = v.toArray();
        if (a.size() != 2) throw DbError("The package has a change without its values before and after.");
        return std::pair(from_json(a[0]), from_json(a[1]));
    };
    const QJsonObject tables = root["tables"].toObject(), texts = root["text"].toObject(), numbers = root["new_numbers"].toObject();
    for (auto t = tables.begin(); t != tables.end(); ++t)
        for (const QJsonValue& v : t.value().toArray()) {
            const QJsonObject o = v.toObject();
            const QString change = o["change"].toString();
            ModPackage::RowChange r;
            r.table = t.key().toStdString();
            r.key = row_of(o["key"]);
            if (change == "edit") {
                const QJsonObject cells = o["cells"].toObject();
                for (auto c = cells.begin(); c != cells.end(); ++c) {
                    const auto [before, after] = pair(c.value());
                    r.cells.push_back({c.key().toStdString(), before, after});
                }
            } else if (change == "add" || change == "remove") {
                r.kind = change == "add" ? Kind::Add : Kind::Remove;
                r.row = row_of(o["row"]);
            } else {
                throw DbError("The package has an unknown kind of change: " + change.toStdString());
            }
            // Without them a change would be for every row
            if (r.key.empty() || (r.kind == Kind::Edit ? r.cells.empty() : r.row.empty())) throw DbError("The package has an incomplete change in " + r.table + ".");
            out.rows.push_back(std::move(r));
        }
    for (auto p = texts.begin(); p != texts.end(); ++p) {
        const QJsonObject languages = p.value().toObject();
        for (auto l = languages.begin(); l != languages.end(); ++l) {
            const auto [before, after] = pair(l.value());
            out.texts.push_back({p.key(), l.key(), before, after});
        }
    }
    for (auto n = numbers.begin(); n != numbers.end(); ++n)
        for (const QJsonValue& v : n.value().toArray()) out.new_numbers[n.key().toStdString()].insert(v.toInteger());
    return out;
}

Unpacked unpack(DbManager& mine, const LocaleFile* text, const std::vector<ModPackage>& packages, const QString& folder) {
    Unpacked out;
    out.base = (folder + "/base.sqlite").toStdString();
    mine.copy_to(out.base);
    DbManager base;
    base.open(out.base, false);

    // Only what this database has room for
    std::vector<std::vector<ModPackage::RowChange>> changes;
    std::map<std::string, std::vector<std::string>> columns;
    std::set<std::string> indexed;
    for (const auto& name : base.table_names()) columns[name] = base.column_names(name);
    base.begin();
    for (const ModPackage& p : packages) {
        auto& list = changes.emplace_back();
        QStringList left_out;
        int gone = 0;
        for (ModPackage::RowChange r : p.rows) {
            const auto known = columns.find(r.table);
            const bool keyed = known != columns.end() && std::all_of(r.key.begin(), r.key.end(), [&](const auto& k) { return has(known->second, k.first); });
            if (!keyed) {
                if (!left_out.contains(qt(r.table))) left_out << qt(r.table);
                continue;
            }
            auto missing = [&](const std::string& column) {
                if (has(known->second, column)) return false;
                if (const QString c = qt(r.table + "." + column); !left_out.contains(c)) left_out << c;
                return true;
            };
            std::erase_if(r.cells, [&](const auto& c) { return missing(c.column); });
            std::erase_if(r.row, [&](const auto& c) { return missing(c.first); });
            if (r.kind == Kind::Edit ? r.cells.empty() : r.row.empty()) continue;
            if (indexed.insert(r.table).second) {
                std::string of;
                for (const auto& [name, value] : r.key) of += (of.empty() ? "" : ", ") + DbManager::quoted(name);
                base.exec("CREATE INDEX " + DbManager::quoted("_package_" + r.table) + " ON " + DbManager::quoted(r.table) + " (" + of + ");");
            }
            if (r.kind == Kind::Edit) {
                std::vector<QVariant> values;
                const std::string at = where(r.key, values);
                if (!base.first("SELECT rowid FROM " + DbManager::quoted(r.table) + at + " LIMIT 1;", values).isValid()) {
                    ++gone;
                    continue;
                }
            }
            list.push_back(std::move(r));
        }
        if (!left_out.isEmpty()) out.notes << QString("%1 changes tables or columns this database does not have; they are left out: %2").arg(p.name, left_out.join(", "));
        if (gone) out.notes << QString("%1 changes %2 rows that this database does not have; they are left out.").arg(p.name).arg(gone);
        // What this database has under a number that is new in the package is something else, or
        // the same package merged before: nothing of it is the package's
        for (const auto& [table, all] : p.new_numbers)
            for (const auto& [of, column] : rows_of_thing(table, columns))
                for (qlonglong n : all) base.run("DELETE FROM " + DbManager::quoted(of) + " WHERE " + DbManager::quoted(column) + "=?;", {n});
    }
    for (const auto& list : changes)
        for (const auto& r : list) {
            if (r.kind == Kind::Add) remove_row(base, r.table, r.key);
            if (r.kind == Kind::Remove) put_row(base, r.table, r.key, r.row);
            if (r.kind == Kind::Edit) set_cells(base, r, false);
        }
    base.commit();

    LocaleFile before;
    const bool with_text = text && text->is_loaded();
    auto save_text = [&](const LocaleFile& file, const QString& path) {
        QFile f(path);
        const auto& xml = file.content();
        if (!f.open(QIODevice::WriteOnly) || f.write(xml.data(), static_cast<qint64>(xml.size())) != static_cast<qint64>(xml.size())) throw DbError("Could not write " + path.toStdString());
    };
    auto put = [&](LocaleFile& file, const ModPackage::TextChange& t, const QVariant& value) {
        if (file.languages().contains(t.language))
            file.set(t.phrase, t.language, !value.isValid() ? QString() : value.toString().isEmpty() ? QString("") : value.toString());
    };
    if (with_text) {
        before = *text;
        for (const ModPackage& p : packages)
            for (const auto& t : p.texts) put(before, t, t.before);
        out.base_text = folder + "/base.xml";
        save_text(before, out.base_text);
    }

    for (size_t i = 0; i < packages.size(); ++i) {
        MergeSource source{packages[i].name, (folder + QString("/%1.sqlite").arg(i)).toStdString(), {}};
        base.copy_to(source.path);
        DbManager db;
        db.open(source.path, false);
        db.begin();
        for (const auto& r : changes[i]) {
            if (r.kind == Kind::Add) put_row(db, r.table, r.key, r.row);
            if (r.kind == Kind::Remove) remove_row(db, r.table, r.key);
            if (r.kind == Kind::Edit) set_cells(db, r, true);
        }
        db.commit();
        if (with_text) {
            LocaleFile after = before;
            for (const auto& t : packages[i].texts) put(after, t, t.after);
            source.text = folder + QString("/%1.xml").arg(i);
            save_text(after, source.text);
        }
        out.sources.push_back(std::move(source));
    }
    return out;
}

} // namespace cdclient_manager
