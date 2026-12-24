#include "checks.h"
#include "client_files.h"
#include "locale_file.h"

#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>

namespace resource_manager {

namespace {

using Reader = std::function<ListRows(DbManager&, Names&)>;

// Names go in after the comparison: a renamed object is no new problem.
ListRows compared(DbManager& db, Names& names, const Reader& read) {
    ListRows now = read(db, names);
    if (!now.note.isEmpty()) return now;
    const std::string backup = DbManager::backup_path(db.path());
    std::set<QString> before;
    const bool known = QFileInfo::exists(QString::fromStdString(backup));
    auto key = [](const std::vector<QVariant>& row) {
        QString out;
        for (const QVariant& v : row) out += DbManager::display(v) + QChar(0x1f);
        return out;
    };
    if (known) {
        DbManager old;
        old.open(backup, false);
        Names old_names(old);
        if (names.locale().is_loaded()) {
            const QString text = backup_of_locale(names.locale().path());
            old_names.locale().load(QFileInfo::exists(text) ? text : names.locale().path());
        }
        for (const auto& row : read(old, old_names).rows) before.insert(key(row));
    } else {
        now.note = "There is no backup to compare with, so new problems are not told apart.";
    }
    const bool named = !now.columns[0].refers.empty() && now.columns[0].refers != "Icons";  // most icons are named by their file
    std::vector<bool> is_new;
    for (const auto& row : now.rows) is_new.push_back(known && !before.contains(key(row)));

    ListRows out;
    out.note = now.note;
    for (size_t c = 0; c < now.columns.size(); ++c) {
        out.columns.push_back(now.columns[c]);
        if (c == 0 && named) out.columns.push_back({"Name", ""});
    }
    if (known) out.columns.push_back({"New", ""});
    size_t fresh = 0;
    for (const bool first : {true, false})
        for (size_t r = 0; r < now.rows.size(); ++r) {
            if (is_new[r] != first) continue;
            fresh += first;
            std::vector<QVariant> row = std::move(now.rows[r]);
            if (named) row.insert(row.begin() + 1, names.name(now.columns[0].refers, row[0].toLongLong()));
            if (known) row.push_back(first ? QVariant("since your edits") : QVariant());
            out.rows.push_back(std::move(row));
        }
    if (known) out.note = fresh ? QString("%1 of these are new since your edits; they come first.").arg(fresh) : QString("None of these is new since your edits.");
    return out;
}

const char* const kNoFolder = "The client's res folder is not known. Choose it in the Preview tab of any object.";

// "" if the file is there, else what is there instead, or "nothing"
QString missing(const std::set<QString>& files, const QString& path, const QString& folder = {}) {
    const QString file = normal_path(path);
    if (files.contains(file) || (!folder.isEmpty() && files.contains(folder + file))) return {};
    const QFileInfo info(file);
    if (info.suffix() == "tga" && files.contains(file.left(file.size() - 3) + "dds")) return "only as .dds";
    if (info.suffix() == "swf" && files.contains(file.left(file.size() - 3) + "gfx")) return "only as .gfx";
    return "nothing";
}

} // namespace

std::set<QString> files_in(const QString& folder) {
    std::set<QString> out;
    const QDir root(folder);
    for (QDirIterator i(folder, QDir::Files, QDirIterator::Subdirectories); i.hasNext();) out.insert(root.relativeFilePath(i.next()).toLower());
    return out;
}

QString normal_path(const QString& path) {
    QStringList parts = QString(path.trimmed()).replace('\\', '/').toLower().split('/', Qt::SkipEmptyParts);
    parts.removeAll(".");
    while (!parts.isEmpty() && parts.first() == "..") parts.removeFirst();
    return parts.join('/');
}

ListRows find_missing_files(DbManager& db, Names& names) {
    const QString res = res_folder(db.path());
    if (res.isEmpty()) return {{}, {}, kNoFolder};
    const auto files = files_in(res);
    return compared(db, names, [&](DbManager& from, Names&) {
        ListRows out{{{"LOT", "Objects"}, {"Part", ""}, {"File", ""}, {"There is", ""}, {"Component ID", ""}}, {}, {}};
        auto look = [&](const char* part, const char* table, const char* column, const char* types, const QString& folder) {
            from.query(std::string("SELECT DISTINCT c.id, x.") + column + ", x.id FROM ComponentsRegistry c JOIN " + table + " x ON x.id=c.component_id WHERE c.component_type IN (" +
                           types + ") AND x." + column + " LIKE '%.%' ORDER BY c.id;",  // others are remarks such as "NO_PHYSICS"
                       [&](sqlite3_stmt* s) {
                           const QString file = from.text(s, 1), there = missing(files, file, folder);
                           if (!there.isEmpty()) out.rows.push_back({from.value(s, 0), part, file, there, from.value(s, 2)});
                       });
        };
        look("Model", "RenderComponent", "render_asset", "2", {});
        look("Icon", "RenderComponent", "icon_asset", "2", {});
        look("Physics", "PhysicsComponent", "physics_asset", "1,3,20,40,47", "physics/");
        look("Client script", "ScriptComponent", "client_script_name", "5", {});
        std::stable_sort(out.rows.begin(), out.rows.end(), [](const auto& a, const auto& b) { return a[0].toLongLong() < b[0].toLongLong(); });
        return out;
    });
}

ListRows find_missing_icons(DbManager& db, Names& names) {
    const QString res = res_folder(db.path());
    if (res.isEmpty()) return {{}, {}, kNoFolder};
    const auto files = files_in(res);
    return compared(db, names, [&](DbManager& from, Names&) {
        std::map<qlonglong, QStringList> users;
        for (const Relation& r : relations()) {
            const auto columns = from.column_names(r.table);
            if (std::string(r.parent) != "Icons" || std::find(columns.begin(), columns.end(), r.column) == columns.end()) continue;
            from.query("SELECT " + DbManager::quoted(r.column) + ", COUNT(*) FROM " + DbManager::quoted(r.table) + " WHERE " + DbManager::quoted(r.column) + " > 0 GROUP BY 1;",
                       [&](sqlite3_stmt* s) { users[sqlite3_column_int64(s, 0)] << QString("%1 (%2)").arg(r.table).arg(sqlite3_column_int(s, 1)); });
        }
        ListRows out{{{"Icon", "Icons"}, {"File", ""}, {"There is", ""}, {"Used by rows of", ""}}, {}, {}};
        std::set<qlonglong> known;
        from.query("SELECT IconID, IconPath FROM Icons ORDER BY IconID;", [&](sqlite3_stmt* s) {
            const qlonglong id = sqlite3_column_int64(s, 0);
            known.insert(id);
            const auto used = users.find(id);
            if (used == users.end()) return;
            const QString file = from.text(s, 1), there = missing(files, file);
            if (!there.isEmpty()) out.rows.push_back({id, file, there, used->second.join(", ")});
        });
        for (const auto& [id, used] : users)
            if (!known.contains(id)) out.rows.push_back({id, QVariant(), "no such icon", used.join(", ")});
        return out;
    });
}

ListRows find_missing_texts(DbManager& db, Names& names) {
    if (!names.locale().is_loaded()) return {{}, {}, "No game text is open: File > Load game text."};
    return compared(db, names, [](DbManager&, Names& from) {
        ListRows out{{{"Phrase", ""}, {"Missing in", ""}, {"Text", ""}}, {}, {}};
        const QStringList languages = from.locale().languages();
        for (const auto& [id, texts] : from.locale().phrases()) {
            QStringList missing;
            QString text;
            for (const QString& l : languages) {
                const auto t = texts.find(l.toStdString());
                const QString here = t == texts.end() ? QString() : QString::fromStdString(t->second);
                if (here.trimmed().isEmpty()) missing << l;
                else if (text.isEmpty()) text = here;
            }
            if (!text.isEmpty() && !missing.isEmpty()) out.rows.push_back({QString::fromStdString(id), missing.join(", "), text});
        }
        return out;
    });
}

ListRows find_nameless(DbManager& db, Names& names) {
    if (!names.locale().is_loaded()) return {{}, {}, "No game text is open: File > Load game text."};
    return compared(db, names, [](DbManager& from, Names& with) {
        ListRows out{{{"What", ""}, {"Number", ""}, {"Name in the database", ""}, {"Missing phrase", ""}}, {}, {}};
        for (const auto& [what, table, key, name] : {std::tuple("Object", "Objects", "id", "COALESCE(NULLIF(displayName,''), name)"), {"Mission", "Missions", "id", "defined_type || ' / ' || COALESCE(defined_subtype,'')"},
                                                     {"Skill", "SkillBehavior", "skillID", "NULL"}})
            from.query(std::string("SELECT ") + key + ", " + name + " FROM " + table + " WHERE localize=1 ORDER BY 1;", [&](sqlite3_stmt* s) {
                const QString phrase = QString("%1_%2_name").arg(table).arg(sqlite3_column_int64(s, 0));
                if (!with.locale().phrases().contains(phrase.toStdString())) out.rows.push_back({what, from.value(s, 0), from.value(s, 1), phrase});
            });
        return out;
    });
}

ListRows find_empty_shops(DbManager& db, Names& names) {
    return compared(db, names, [](DbManager& from, Names&) {
        ListRows out{{{"LOT", "Objects"}, {"Loot matrix", ""}, {"Why", ""}}, {}, {}};
        // minToDrop or maxToDrop 0 is usual here: such a shop sells the whole table
        from.query("SELECT c.id, v.LootMatrixIndex, v.id, (SELECT COUNT(*) FROM LootMatrix m WHERE m.LootMatrixIndex=v.LootMatrixIndex),"
                   " (SELECT COUNT(*) FROM LootMatrix m JOIN LootTable t ON t.LootTableIndex=m.LootTableIndex WHERE m.LootMatrixIndex=v.LootMatrixIndex)"
                   " FROM ComponentsRegistry c LEFT JOIN VendorComponent v ON v.id=c.component_id WHERE c.component_type=16 ORDER BY c.id;",
                   [&](sqlite3_stmt* s) {
                       if (sqlite3_column_int(s, 4)) return;
                       const bool row = sqlite3_column_type(s, 2) != SQLITE_NULL;
                       out.rows.push_back({from.value(s, 0), from.value(s, 1), !row ? "its VendorComponent is not there" : sqlite3_column_int(s, 3) ? "its loot tables have no items" : "its loot matrix is not there"});
                   });
        return out;
    });
}

std::set<qlonglong> obtainable(DbManager& db) {
    std::set<qlonglong> out, matrices, tables;
    auto add = [&](std::set<qlonglong>& to, const std::string& sql) {
        try {
            db.query(sql, [&](sqlite3_stmt* s) { to.insert(sqlite3_column_int64(s, 0)); });
        } catch (const DbError&) {}  // a version without that table or column
    };
    for (const auto& [table, type] : {std::pair("DestructibleComponent", "7"), {"PackageComponent", "53"}, {"VendorComponent", "16"}})
        add(matrices, std::string("SELECT DISTINCT x.LootMatrixIndex FROM ComponentsRegistry c JOIN ") + table + " x ON x.id=c.component_id WHERE c.component_type=" + type + ";");
    add(matrices, "SELECT DISTINCT LootMatrixIndex FROM ActivityRewards;");
    add(matrices, "SELECT DISTINCT lootMatrixID FROM SmashableChain;");
    db.query("SELECT LootMatrixIndex, LootTableIndex FROM LootMatrix;", [&](sqlite3_stmt* s) { if (matrices.contains(sqlite3_column_int64(s, 0))) tables.insert(sqlite3_column_int64(s, 1)); });
    db.query("SELECT LootTableIndex, itemid FROM LootTable;", [&](sqlite3_stmt* s) { if (tables.contains(sqlite3_column_int64(s, 0))) out.insert(sqlite3_column_int64(s, 1)); });
    for (const char* slot : {"1", "2", "3", "4"}) {
        add(out, std::string("SELECT DISTINCT reward_item") + slot + " FROM Missions;");
        add(out, std::string("SELECT DISTINCT reward_item") + slot + "_repeatable FROM Missions WHERE repeatable;");
    }
    add(out, "SELECT DISTINCT attachmentLOT FROM MissionEmail;");
    add(out, "SELECT DISTINCT value FROM Rewards WHERE RewardType=0;");
    add(out, "SELECT DISTINCT attachmentLOT FROM RewardCodes;");
    add(out, "SELECT DISTINCT PuzzleModelLot FROM TamingBuildPuzzles;");
    add(out, "SELECT DISTINCT itemLOT FROM ItemProxies;");
    static const QRegularExpression other("[^0-9]+");
    db.query("SELECT i.subItems FROM ItemComponent i JOIN ComponentsRegistry c ON c.component_id=i.id AND c.component_type=11 WHERE i.subItems<>'';", [&](sqlite3_stmt* s) {
        for (const QString& lot : db.text(s, 0).split(other, Qt::SkipEmptyParts)) out.insert(lot.toLongLong());
    });
    return out;
}

ListRows find_unobtainable(DbManager& db, Names& names) {
    return compared(db, names, [](DbManager& from, Names&) {
        const auto given = obtainable(from);
        ListRows out{{{"LOT", "Objects"}, {"Type", ""}, {"Worn on", ""}, {"Price", ""}}, {}, {}};
        from.query("SELECT DISTINCT o.id, o.type, i.equipLocation, i.baseValue FROM ComponentsRegistry c JOIN Objects o ON o.id=c.id JOIN ItemComponent i ON i.id=c.component_id"
                   " WHERE c.component_type=11 ORDER BY o.id;",
                   [&](sqlite3_stmt* s) { if (!given.contains(sqlite3_column_int64(s, 0))) out.rows.push_back({from.value(s, 0), from.value(s, 1), from.value(s, 2), from.value(s, 3)}); });
        return out;
    });
}

} // namespace resource_manager
