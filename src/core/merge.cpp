#include "merge.h"
#include "editor.h"
#include "locale_file.h"
#include "numbers.h"
#include "relations.h"

#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <memory>
#include <tuple>
#include <set>

namespace resource_manager {

namespace {

using Row = std::vector<QVariant>;

// What tells rows apart where the first column does not. `number` is a column that only counts
// the rows: it is no part of a change, and a row that is added gets a free one.
struct TableKey { const char* table; std::vector<const char*> columns; const char* number; };
const std::vector<TableKey>& table_keys() {
    static const std::vector<TableKey> list = {
        {"ActivityRewards", {"objectTemplate", "ActivityRewardIndex"}, ""},
        {"ActivityText", {"activityID", "type"}, ""},
        {"Animations", {"animationGroupID", "animation_type", "animation_name"}, ""},
        {"BehaviorEffect", {"effectID", "effectType"}, ""},
        {"BehaviorParameter", {"behaviorID", "parameterID"}, ""},
        {"BuffParameters", {"BuffID", "ParameterName"}, ""},
        {"ComponentsRegistry", {"id", "component_type"}, ""},
        {"CurrencyTable", {"currencyIndex", "npcminlevel"}, "id"},
        {"DBExclude", {"table", "column"}, ""},
        {"InventoryComponent", {"id", "itemid"}, ""},
        {"ItemSetSkills", {"SkillSetID", "SkillID"}, ""},
        {"LootMatrix", {"LootMatrixIndex", "LootTableIndex"}, "id"},
        {"LootTable", {"LootTableIndex", "itemid"}, "id"},
        {"MissionNPCComponent", {"id", "missionID"}, ""},
        {"MissionTasks", {"uid"}, ""},
        {"ObjectSkills", {"objectTemplate", "skillID"}, ""},
        {"RenderComponentFlash", {"id", "interactive", "animated", "nodeName"}, "_uid"},
        {"SmashableChain", {"chainIndex", "chainLevel"}, ""},
        {"VehicleStatMap", {"id", "ModuleStat", "HavokStat"}, ""},
        {"ZoneSummary", {"zoneID", "type", "value"}, "_uniqueID"},
        {"mapIcon", {"LOT", "iconID", "iconState"}, ""},
    };
    return list;
}
const TableKey* table_key(const std::string& table) {
    for (const TableKey& k : table_keys())
        if (table == k.table) return &k;
    return nullptr;
}

// Converters differ in how they keep a number; the game has 32-bit floats.
bool same(const QVariant& a, const QVariant& b) {
    if (a.isValid() != b.isValid()) return false;
    if (a.typeId() == QMetaType::Double || b.typeId() == QMetaType::Double) {
        bool number_a = false, number_b = false;
        const float x = static_cast<float>(a.toDouble(&number_a)), y = static_cast<float>(b.toDouble(&number_b));
        if (number_a && number_b) return x == y;
    }
    return a == b;
}

struct Table {
    bool there = false;
    std::vector<bool> has;             // which of the columns
    std::vector<QString> order;
    QHash<QString, Row> rows;
    bool doubles = false;              // two rows with one key
};

QString text_of(const Row& row, const std::vector<size_t>& columns) {
    QString out;
    for (size_t i : columns) out += (row[i].isValid() ? "=" + DbManager::display(row[i]) : QString("0")) + QChar(0x1f);
    return out;
}

// Rows with the columns of the open database; one that is missing stays NULL.
Table read_table(DbManager& db, const std::string& name, const std::vector<std::string>& columns, const std::vector<size_t>& key, const Numbers* numbers, const std::string& only) {
    Table t;
    t.there = db.has_table(name);
    if (!t.there) return t;
    const auto own = db.column_names(name);
    std::string list;
    for (const auto& c : columns) {
        t.has.push_back(std::find(own.begin(), own.end(), c) != own.end());
        list += (list.empty() ? "" : ", ") + (t.has.back() ? DbManager::quoted(c) : std::string("NULL"));
    }
    db.query("SELECT " + list + " FROM " + DbManager::quoted(name) + only + ";", [&](sqlite3_stmt* s) {
        Row row;
        row.reserve(columns.size());
        for (size_t i = 0; i < columns.size(); ++i) row.push_back(db.value(s, static_cast<int>(i)));
        if (numbers) numbers->change(name, columns, row);
        const QString k = text_of(row, key);
        if (t.rows.contains(k)) t.doubles = true;
        else t.order.push_back(k);
        t.rows.insert(k, std::move(row));
    });
    return t;
}

bool own_table(const std::string& name) { return !name.starts_with("_") && !name.starts_with("sqlite_") && name != "sysdiagrams" && name != "dtproperties"; }

std::unique_ptr<DbManager> opened(const std::string& path) {
    auto db = std::make_unique<DbManager>();
    db->open(path, false);
    return db;
}

// The rows of the things with these numbers: their own and those that belong to them.
struct ThingRows {
    struct Part { std::string table; std::vector<std::string> columns; std::vector<Row> rows; };
    std::map<qlonglong, std::vector<Part>> of;
};
ThingRows rows_of(DbManager& db, const std::string& parent, const std::set<qlonglong>& numbers, const std::map<std::string, std::vector<std::string>>& columns_of) {
    ThingRows out;
    for (const auto& [table, column] : rows_of_thing(parent, columns_of)) {
        if (!db.has_table(table)) continue;
        const auto own = db.column_names(table);
        std::string list;
        std::vector<std::string> columns;
        const TableKey* key = table_key(table);
        for (const auto& c : columns_of.at(table)) {
            if (std::find(own.begin(), own.end(), c) == own.end() || (key && c == key->number)) continue;
            columns.push_back(c);
            list += (list.empty() ? "" : ", ") + DbManager::quoted(c);
        }
        const auto at = std::find(columns.begin(), columns.end(), column);
        if (at == columns.end()) continue;
        const int index = static_cast<int>(at - columns.begin());
        db.query("SELECT " + list + " FROM " + DbManager::quoted(table) + " WHERE " + DbManager::quoted(column) + " IS NOT NULL;", [&](sqlite3_stmt* s) {
            const qlonglong n = sqlite3_column_int64(s, index);
            if (!numbers.contains(n)) return;
            auto& parts = out.of[n];
            if (parts.empty() || parts.back().table != table) parts.push_back({table, columns, {}});
            Row& row = parts.back().rows.emplace_back();
            for (size_t i = 0; i < columns.size(); ++i) row.push_back(db.value(s, static_cast<int>(i)));
        });
    }
    return out;
}

// What a number stands for in one database, to compare with another.
QStringList meaning(const ThingRows& rows, qlonglong n, const Numbers& numbers) {
    QStringList out;
    const auto it = rows.of.find(n);
    if (it == rows.of.end()) return out;
    for (const auto& part : it->second)
        for (Row row : part.rows) {
            numbers.change(part.table, part.columns, row);
            QString text = QString::fromStdString(part.table);
            for (size_t i = 0; i < part.columns.size(); ++i) {
                QVariant v = row[i];
                if (!v.isValid()) continue;
                if (v.typeId() == QMetaType::Double) v = QString::number(static_cast<float>(v.toDouble()), 'g', 9);  // like same()
                text += QString("|%1=%2").arg(QString::fromStdString(part.columns[i]), DbManager::display(v));
            }
            out << text;
        }
    out.sort();
    return out;
}

using Texts = std::map<std::string, std::map<std::string, std::string>>;

void plan_text(MergePlan& plan, const LocaleFile& mine, const QString& base_path, const std::vector<MergeSource>& sources, const std::vector<Numbers>& numbers) {
    const bool based = !base_path.isEmpty();
    LocaleFile base;
    if (based) base.load(base_path);
    std::vector<std::optional<Texts>> theirs(sources.size());
    std::vector<QStringList> languages(sources.size());
    std::set<std::string> ids;
    for (size_t s = 0; s < sources.size(); ++s) {
        if (sources[s].text.isEmpty()) {
            plan.notes << QString("%1: no locale.xml was found for it, so its game text is not compared.").arg(sources[s].name);
            continue;
        }
        if (QFileInfo(sources[s].text) == QFileInfo(mine.path())) {
            plan.notes << QString("%1 has the same locale.xml as the open database.").arg(sources[s].name);
            continue;
        }
        LocaleFile file;
        file.load(sources[s].text);
        languages[s] = file.languages();
        QStringList more;
        for (const QString& l : file.languages())
            if (!mine.languages().contains(l)) more << l;
        if (!more.isEmpty()) plan.notes << QString("%1 has languages the open game text does not have; they are left out: %2").arg(sources[s].name, more.join(", "));
        theirs[s].emplace();
        for (const auto& [id, texts] : file.phrases()) (*theirs[s])[numbers[s].phrase(id)] = texts;
        for (const auto& [id, texts] : *theirs[s]) ids.insert(id);
    }
    if (based)
        for (const auto& [id, texts] : base.phrases()) ids.insert(id);
    auto text = [](const Texts& all, const std::string& id, const std::string& language) {
        const auto phrase = all.find(id);
        if (phrase == all.end()) return QVariant();
        const auto t = phrase->second.find(language);
        return t == phrase->second.end() ? QVariant() : QVariant(QString::fromStdString(t->second));
    };
    for (const std::string& id : ids)
        for (const QString& language : mine.languages()) {
            const std::string l = language.toStdString();
            MergeItem item;
            item.table = kGameText;
            item.key = {{"phrase", QString::fromStdString(id)}};
            item.column = l;
            item.has_mine = true;
            item.has_base = based;
            item.mine = text(mine.phrases(), id, l);
            item.base = based ? text(base.phrases(), id, l) : QVariant();
            const QVariant from = based ? item.base : item.mine;
            for (size_t s = 0; s < theirs.size(); ++s) {
                if (!theirs[s] || !languages[s].contains(language)) continue;
                const QVariant value = text(*theirs[s], id, l);
                if (same(value, from) || same(value, item.mine) || (!based && !value.isValid())) continue;
                auto o = std::find_if(item.options.begin(), item.options.end(), [&](const MergeOption& x) { return same(x.value, value); });
                if (o == item.options.end()) o = item.options.insert(o, {value, {}, {}});
                o->from.push_back(static_cast<int>(s));
            }
            if (item.options.empty()) continue;
            item.conflict = item.options.size() > 1 || !same(item.mine, from);
            item.choice = item.conflict ? -1 : 0;
            plan.items.push_back(std::move(item));
        }
}

} // namespace

MergePlan plan_merge(DbManager& mine, const std::string& base_path, const std::vector<MergeSource>& sources, const NewNumbers& new_ones, const LocaleFile* open_text,
                     const QString& base_text, const Touched* touched) {
    MergePlan plan;
    const bool with_base = !base_path.empty();
    std::unique_ptr<DbManager> base = with_base ? opened(base_path) : nullptr;
    std::vector<std::unique_ptr<DbManager>> others;
    std::vector<Numbers> numbers;
    for (size_t i = 0; i < sources.size(); ++i) {
        others.push_back(opened(sources[i].path));
        numbers.emplace_back(new_ones, static_cast<int>(i));
    }

    std::map<std::string, std::vector<std::string>> columns_of;
    for (const auto& name : mine.table_names())
        if (own_table(name)) columns_of[name] = mine.column_names(name);
    for (size_t i = 0; i < others.size(); ++i) {
        QStringList more_tables, more_columns, fewer;
        for (const auto& name : others[i]->table_names()) {
            if (!own_table(name)) continue;
            const auto known = columns_of.find(name);
            if (known == columns_of.end()) {
                more_tables << QString::fromStdString(name);
                continue;
            }
            for (const auto& c : others[i]->column_names(name))
                if (std::find(known->second.begin(), known->second.end(), c) == known->second.end()) more_columns << QString::fromStdString(name + "." + c);
        }
        for (const auto& [name, columns] : columns_of)
            if (!others[i]->has_table(name)) fewer << QString::fromStdString(name);
        if (!more_tables.isEmpty()) plan.notes << QString("%1 has tables this database does not have; they are left out: %2").arg(sources[i].name, more_tables.join(", "));
        if (!more_columns.isEmpty()) plan.notes << QString("%1 has columns this database does not have; they are left out: %2").arg(sources[i].name, more_columns.join(", "));
        if (!fewer.isEmpty()) plan.notes << QString("%1 lacks these tables, so nothing in them changes: %2").arg(sources[i].name, fewer.join(", "));
    }

    for (const auto& [name, columns] : columns_of) {
        std::string only;
        if (touched) {
            const auto rows = touched->find(name);
            if (rows == touched->end()) continue;
            const std::set<qlonglong>& n = rows->second.numbers;
            if (!rows->second.all && n.size() < 20000) {
                only = " WHERE " + DbManager::quoted(rows->second.column) + " IN (";
                for (qlonglong k : n) only += std::to_string(k) + ",";
                for (const auto& [from, to] : new_ones) only += std::to_string(to) + ",";  // what the open database has there
                only.back() = ')';
                only += " ORDER BY rowid";
            }
        }
        const TableKey* known = table_key(name);
        std::vector<size_t> key, every(columns.size());
        for (size_t i = 0; i < columns.size(); ++i) every[i] = i;
        size_t counter = columns.size();  // the column that only counts
        if (known) {
            for (const char* c : known->columns)
                if (const auto it = std::find(columns.begin(), columns.end(), c); it != columns.end()) key.push_back(static_cast<size_t>(it - columns.begin()));
            if (key.size() != known->columns.size()) key.clear();
            counter = static_cast<size_t>(std::find(columns.begin(), columns.end(), known->number) - columns.begin());
        } else if (!columns.empty()) {
            key = {0};
        }
        Table here, before;
        std::vector<Table> theirs;
        auto read = [&] {
            here = read_table(mine, name, columns, key, nullptr, only);
            before = with_base ? read_table(*base, name, columns, key, nullptr, only) : Table();
            theirs.clear();
            for (size_t i = 0; i < others.size(); ++i) theirs.push_back(read_table(*others[i], name, columns, key, &numbers[i], only));
        };
        if (!key.empty()) read();
        const auto missing_key = [&](const Table& t) { return t.there && std::any_of(key.begin(), key.end(), [&](size_t i) { return !t.has[i]; }); };
        const bool doubles = here.doubles || before.doubles || std::any_of(theirs.begin(), theirs.end(), [](const Table& t) { return t.doubles; });
        if (key.empty() || doubles || missing_key(before) || std::any_of(theirs.begin(), theirs.end(), missing_key)) {
            key = every;  // whole rows
            counter = columns.size();
            read();
            plan.notes << QString("%1: nothing tells its rows apart, so an edited row is one removed and one added.").arg(QString::fromStdString(name));
        }
        const bool based = with_base && before.there;

        auto key_values = [&](const Row& row) {
            RowValues out;
            for (size_t i : key) out.emplace_back(columns[i], row[i]);
            return out;
        };
        auto counts = [&](size_t i, const Table& t) { return i != counter && t.has[i]; };
        auto find = [](const Table& t, const QString& k) {
            const auto it = t.rows.constFind(k);
            return it == t.rows.constEnd() ? nullptr : &it.value();
        };
        // The rows of the sources as options, equal ones together
        auto whole_rows = [&](const QString& k, const std::vector<int>& who) {
            std::vector<MergeOption> options;
            std::vector<const Row*> shown;
            for (int s : who) {
                const Table& t = theirs[static_cast<size_t>(s)];
                const Row* row = find(t, k);
                size_t o = 0;
                for (; o < options.size(); ++o) {
                    bool equal = true;
                    for (size_t i = 0; equal && i < columns.size(); ++i) equal = i == counter || same((*shown[o])[i], (*row)[i]);
                    if (equal) break;
                }
                if (o == options.size()) {
                    MergeOption option;
                    for (size_t i = 0; i < columns.size(); ++i)
                        if (t.has[i]) option.row.emplace_back(columns[i], (*row)[i]);
                    options.push_back(std::move(option));
                    shown.push_back(row);
                }
                options[o].from.push_back(s);
            }
            return options;
        };

        std::vector<QString> all;
        QSet<QString> seen;
        auto take = [&](const Table& t) {
            for (const QString& k : t.order)
                if (!seen.contains(k)) {
                    seen.insert(k);
                    all.push_back(k);
                }
        };
        if (based) take(before);
        for (const Table& t : theirs) take(t);
        for (const QString& k : all) {
            const Row* m = find(here, k);
            const Row* b = based ? find(before, k) : m;
            std::vector<int> have, lack;
            for (size_t s = 0; s < theirs.size(); ++s)
                if (theirs[s].there) (find(theirs[s], k) ? have : lack).push_back(static_cast<int>(s));
            auto differs = [&](int s) {
                const Table& t = theirs[static_cast<size_t>(s)];
                const Row* row = find(t, k);
                for (size_t i = 0; i < columns.size(); ++i)
                    if (counts(i, t) && !same((*row)[i], (*b)[i])) return true;
                return false;
            };
            MergeItem item;
            item.table = name;
            item.has_base = based && b;
            item.has_mine = m;
            if (!m) {
                std::vector<int> who;
                for (int s : have)
                    if (!b || differs(s)) who.push_back(s);  // unchanged there and removed here: stays removed
                if (who.empty()) continue;
                item.kind = MergeItem::Kind::Add;
                item.options = whole_rows(k, who);
                item.key = key_values(*find(theirs[static_cast<size_t>(who.front())], k));
                item.conflict = b || item.options.size() > 1;
                item.choice = item.conflict ? -1 : 0;
                plan.items.push_back(std::move(item));
                continue;
            }
            item.key = key_values(*m);
            if (b && based && !lack.empty()) {
                MergeItem gone = item;
                gone.kind = MergeItem::Kind::Remove;
                gone.options.push_back({{}, {}, lack});
                for (size_t i = 0; i < columns.size(); ++i) gone.conflict |= i != counter && !same((*m)[i], (*b)[i]);
                gone.conflict |= std::any_of(have.begin(), have.end(), differs);
                gone.choice = gone.conflict ? -1 : 0;
                plan.items.push_back(std::move(gone));
            }
            for (size_t i = 0; i < columns.size(); ++i) {
                MergeItem cell = item;
                for (int s : have) {
                    const Table& t = theirs[static_cast<size_t>(s)];
                    if (!counts(i, t)) continue;
                    const QVariant& value = (*find(t, k))[i];
                    if ((b && same(value, (*b)[i])) || same(value, (*m)[i])) continue;
                    auto o = std::find_if(cell.options.begin(), cell.options.end(), [&](const MergeOption& x) { return same(x.value, value); });
                    if (o == cell.options.end()) o = cell.options.insert(o, {value, {}, {}});
                    o->from.push_back(s);
                }
                if (cell.options.empty()) continue;
                cell.column = columns[i];
                cell.mine = (*m)[i];
                if (item.has_base) cell.base = (*b)[i];
                cell.conflict = !b || cell.options.size() > 1 || !same((*m)[i], (*b)[i]);
                cell.choice = cell.conflict ? -1 : 0;
                plan.items.push_back(std::move(cell));
            }
        }
    }

    if (open_text && open_text->is_loaded()) plan_text(plan, *open_text, base_text, sources, numbers);
    else if (open_text) plan.notes << "No game text is open (File > Load game text), so none is compared.";

    if (!with_base) return plan;
    struct Shared {
        Parent parent;
        std::map<qlonglong, std::vector<int>> owners;  // new numbers that more than one database has
        std::map<int, ThingRows> rows;
    };
    std::vector<Shared> shared;
    for (const Parent& p : parents()) {
        if (!columns_of.contains(p.table)) continue;
        const std::set<qlonglong> old = numbers_of(*base, p.table, p.column);
        Shared one{p, {}, {}};
        auto look = [&](DbManager& db, int who) {
            for (qlonglong n : numbers_of(db, p.table, p.column))
                if (!old.contains(n) && !(who >= 0 && numbers[static_cast<size_t>(who)].has(p.table, n))) one.owners[n].push_back(who);
        };
        look(mine, -1);
        for (size_t i = 0; i < others.size(); ++i) look(*others[i], static_cast<int>(i));
        std::erase_if(one.owners, [](const auto& o) { return o.second.size() < 2; });
        if (one.owners.empty()) continue;
        std::set<qlonglong> all;
        for (const auto& [n, who] : one.owners) all.insert(n);
        one.rows[-1] = rows_of(mine, p.table, all, columns_of);
        for (size_t i = 0; i < others.size(); ++i) one.rows[static_cast<int>(i)] = rows_of(*others[i], p.table, all, columns_of);
        shared.push_back(std::move(one));
    }
    // Two skills with equal rows are different things as well when what they refer to is, so the
    // numbers known to clash count as different ones, until no more are found. Behaviors refer to
    // each other over many steps.
    std::vector<Numbers> apart{Numbers()};  // of the open database, then of each source
    apart.insert(apart.end(), numbers.begin(), numbers.end());
    for (bool more = true; more;) {
        more = false;
        for (Shared& s : shared)
            std::erase_if(s.owners, [&](const auto& o) {
                const auto& [n, who] = o;
                auto means = [&](int w) { return meaning(s.rows[w], n, apart[static_cast<size_t>(w + 1)]); };
                const QStringList first = means(who.front());
                if (std::none_of(who.begin() + 1, who.end(), [&](int w) { return means(w) != first; })) return false;
                plan.clashes.push_back({s.parent.table, s.parent.column, n, who, !fixed_number(s.parent.table, n)});
                if (!plan.clashes.back().can_change) return true;
                for (size_t i = 1; i < who.size(); ++i) apart[static_cast<size_t>(who[i] + 1)].set(s.parent.table, n, -n * static_cast<qlonglong>(sources.size() + 1) - who[i]);
                return more = true;
            });
    }
    std::stable_sort(plan.clashes.begin(), plan.clashes.end(), [](const NumberClash& a, const NumberClash& b) { return std::tie(a.table, a.number) < std::tie(b.table, b.number); });
    return plan;
}

NewNumbers new_numbers(DbManager& mine, const std::vector<MergeSource>& sources, const std::vector<NumberClash>& clashes, NewNumbers given) {
    std::vector<std::unique_ptr<DbManager>> others;
    for (const MergeSource& s : sources) others.push_back(opened(s.path));
    std::map<std::string, std::set<qlonglong>> used;
    for (const auto& [key, to] : given) used[std::get<1>(key)].insert(to);
    std::set<std::string> read;
    for (const NumberClash& c : clashes) {
        if (!c.can_change) continue;
        auto& numbers = used[c.table];
        if (read.insert(c.table).second) {
            auto look = [&](DbManager& db) {
                if (db.has_table(c.table))
                    db.query("SELECT DISTINCT " + DbManager::quoted(c.column) + " FROM " + DbManager::quoted(c.table) + ";", [&](sqlite3_stmt* s) { numbers.insert(sqlite3_column_int64(s, 0)); });
            };
            look(mine);
            for (const auto& db : others) look(*db);
        }
        for (size_t i = 1; i < c.who.size(); ++i) {
            qlonglong free = c.number + 1;
            while (numbers.contains(free) || fixed_number(c.table, free)) ++free;
            if (free > 2147483647) throw DbError("No free number is left in " + c.table + ".");
            numbers.insert(free);
            given[{c.who[i], c.table, c.number}] = free;
        }
    }
    return given;
}

std::vector<std::pair<std::string, std::string>> numbered_things() {
    std::vector<std::pair<std::string, std::string>> out;
    for (const Parent& p : parents()) out.emplace_back(p.table, p.column);
    return out;
}

std::set<qlonglong> numbers_of(DbManager& db, const std::string& table, const std::string& column) {
    std::set<qlonglong> out;
    const auto own = db.column_names(table);
    if (std::find(own.begin(), own.end(), column) != own.end())
        db.query("SELECT DISTINCT " + DbManager::quoted(column) + " FROM " + DbManager::quoted(table) + " WHERE " + DbManager::quoted(column) + " > 0;",
                 [&](sqlite3_stmt* s) { out.insert(sqlite3_column_int64(s, 0)); });
    return out;
}

std::vector<std::pair<std::string, std::string>> rows_of_thing(const std::string& table, const std::map<std::string, std::vector<std::string>>& columns) {
    std::vector<std::pair<std::string, std::string>> out;
    auto add = [&](const std::string& t, const std::string& c) {
        const auto known = columns.find(t);
        const std::pair one(t, c);
        if (known != columns.end() && std::find(known->second.begin(), known->second.end(), c) != known->second.end() && std::find(out.begin(), out.end(), one) == out.end()) out.push_back(one);
    };
    for (const Parent& p : parents())
        if (p.table == table) add(p.table, p.column);
    // Its own rows: those with this number in front
    for (const Relation& r : relations()) {
        if (table != r.parent) continue;
        const auto known = columns.find(r.table);
        const TableKey* k = table_key(r.table);
        // Where several columns tell the rows apart the first of those counts: LootTable begins with
        // the item, but its rows belong to the table of loot
        const bool several = k && k->columns.size() > 1;
        if ((!several && known != columns.end() && known->second.front() == r.column) || (k && std::string(k->columns.front()) == r.column)) add(r.table, r.column);
    }
    return out;
}

bool same_value(const QVariant& a, const QVariant& b) { return same(a, b); }

const MergeOption* own_option(const MergeItem& item) { return !item.options.empty() && item.options.back().from == std::vector<int>{kOwn} ? &item.options.back() : nullptr; }

void set_result(MergeItem& item, const std::string& column, const QVariant& value) {
    MergeOption own;
    own.from = {kOwn};
    const bool added = item.kind == MergeItem::Kind::Add;
    if (item.kind == MergeItem::Kind::Remove || (added && item.choice < 0)) return;
    if (added) {
        own.row = item.options.at(static_cast<size_t>(item.choice)).row;
        const auto cell = std::find_if(own.row.begin(), own.row.end(), [&](const auto& c) { return c.first == column; });
        if (cell == own.row.end()) own.row.emplace_back(column, value);
        else cell->second = value;
    } else {
        own.value = value;
    }
    if (own_option(item)) item.options.pop_back();
    if (!added && same(value, item.mine)) {
        item.choice = -1;
        return;
    }
    auto equal = [&](const MergeOption& o) {
        if (!added) return same(o.value, value);
        return o.row.size() == own.row.size() && std::equal(o.row.begin(), o.row.end(), own.row.begin(), [](const auto& a, const auto& b) { return a.first == b.first && same(a.second, b.second); });
    };
    const auto it = std::find_if(item.options.begin(), item.options.end(), equal);
    item.choice = static_cast<int>(it - item.options.begin());
    if (it == item.options.end()) item.options.push_back(std::move(own));
}

int decide_by_order(MergePlan& plan) {
    int count = 0;
    auto last = [](const MergeOption& o) { return o.from.empty() ? -1 : *std::max_element(o.from.begin(), o.from.end()); };
    for (size_t from = 0; from < plan.items.size();) {
        size_t to = from;
        int edited = -1;  // the last source that changed something in the row, to weigh a removal against
        for (; to < plan.items.size() && plan.items[to].table == plan.items[from].table && plan.items[to].key == plan.items[from].key; ++to)
            if (plan.items[to].kind != MergeItem::Kind::Remove)
                for (const MergeOption& o : plan.items[to].options) edited = std::max(edited, last(o));
        for (; from < to; ++from) {
            MergeItem& item = plan.items[from];
            if (!item.conflict || item.decided) continue;
            const auto best = std::max_element(item.options.begin(), item.options.end(), [&](const auto& a, const auto& b) { return last(a) < last(b); });
            item.choice = item.kind == MergeItem::Kind::Remove && last(*best) < edited ? -1 : static_cast<int>(best - item.options.begin());
            item.decided = item.by_order = true;
            ++count;
        }
    }
    return count;
}

int apply_merge(Batch& batch, const MergePlan& plan) {
    DbManager& db = batch.db;
    int changed = 0;
    for (size_t from = 0; from < plan.items.size();) {
        const std::string& table = plan.items[from].table;
        size_t to = from;
        bool any = false;
        for (; to < plan.items.size() && plan.items[to].table == table; ++to) any |= plan.items[to].choice >= 0;
        if (!any) {
            from = to;
            continue;
        }
        if (table == kGameText) {
            std::set<QString> phrases;
            for (; from < to; ++from) {
                const MergeItem& item = plan.items[from];
                if (item.choice < 0) continue;
                const QVariant& text = item.options.at(static_cast<size_t>(item.choice)).value;
                const QString phrase = item.key.front().second.toString();
                batch.set_text(phrase, QString::fromStdString(item.column), text.isValid() ? (text.toString().isEmpty() ? QString("") : text.toString()) : QString());
                changed += phrases.insert(phrase).second;
            }
            continue;
        }
        // Where every row is, once for the table
        const auto columns = db.column_names(table);
        std::vector<size_t> key;
        for (const auto& [name, value] : plan.items[from].key) key.push_back(static_cast<size_t>(std::find(columns.begin(), columns.end(), name) - columns.begin()));
        QHash<QString, qlonglong> rowids;
        db.query("SELECT rowid, * FROM " + DbManager::quoted(table) + ";", [&](sqlite3_stmt* s) {
            Row row(columns.size());
            for (size_t i : key) row[i] = db.value(s, static_cast<int>(i) + 1);
            rowids.insert(text_of(row, key), sqlite3_column_int64(s, 0));
        });
        const TableKey* known = table_key(table);
        const std::string counter = known ? known->number : "";
        std::set<qlonglong> taken;
        if (!counter.empty())
            db.query("SELECT " + DbManager::quoted(counter) + " FROM " + DbManager::quoted(table) + ";", [&](sqlite3_stmt* s) { taken.insert(sqlite3_column_int64(s, 0)); });
        QSet<QString> gone, touched;
        for (; from < to; ++from) {
            const MergeItem& item = plan.items[from];
            if (item.choice < 0) continue;
            const MergeOption& option = item.options.at(static_cast<size_t>(item.choice));
            Row values(columns.size());
            for (size_t i = 0; i < key.size(); ++i) values[key[i]] = item.key[i].second;
            const QString k = text_of(values, key);
            if (item.kind == MergeItem::Kind::Add) {
                RowValues row = option.row;
                for (auto& [name, value] : row)
                    if (!counter.empty() && name == counter && taken.contains(value.toLongLong())) value = *taken.rbegin() + 1;
                for (const auto& [name, value] : row)
                    if (!counter.empty() && name == counter) taken.insert(value.toLongLong());
                batch.insert(table, row);
                ++changed;
                continue;
            }
            if (gone.contains(k)) continue;  // removed, so its other changes have no place
            const auto it = rowids.constFind(k);
            if (it == rowids.constEnd()) throw DbError("A row to change is not in " + table + " any more. Compare again.");
            if (item.kind == MergeItem::Kind::Remove) {
                batch.remove(table, it.value());
                gone.insert(k);
                ++changed;
            } else {
                batch.set(table, it.value(), item.column, option.value);
                if (!touched.contains(k)) ++changed;
                touched.insert(k);
            }
        }
    }
    return changed;
}

} // namespace resource_manager
