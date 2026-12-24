#pragma once
// merge.h — compares several CDClient databases and puts their changes into the open one.
//
// With the database they were all made from (the base), each one's own changes are known, also
// removed rows. Without it, everything that differs from the open database counts as a change and
// nothing counts as removed.

#include "numbers.h"

#include <map>
#include <set>

namespace resource_manager {

class Batch;
class LocaleFile;

// MergeItem.table of the game text: the key is the phrase ID, the columns are languages, and every
// change is an Edit; NULL is no text.
inline constexpr const char* kGameText = "locale.xml";

struct MergeSource {
    QString name;
    std::string path;  // SQLite
    QString text = {}; // its locale.xml, or empty
};

inline constexpr int kOwn = -2;  // in MergeOption.from: put together or typed by hand

struct MergeOption {
    QVariant value;        // Edit: the cell
    RowValues row;         // Add: the row, with the columns the open database has
    std::vector<int> from; // the sources that have it
};

struct MergeItem {
    enum class Kind { Add, Edit, Remove };
    std::string table;
    RowValues key;  // the columns that tell the rows of the table apart
    Kind kind = Kind::Edit;
    std::string column;  // Edit
    bool has_base = false, has_mine = false;
    QVariant base, mine;  // Edit: the cells
    std::vector<MergeOption> options;
    bool conflict = false;  // the sources disagree, or the open database has a change of its own
    int choice = -1;        // which option is taken; -1: the open database stays as it is
    bool decided = false;   // somebody looked at it,
    bool by_order = false;  // or decide_by_order() did
};
bool same_value(const QVariant& a, const QVariant& b);
// Give the cell of an Edit, or one cell of the row an Add takes, this value. That is another option
// if no version is like it, and replaces the last one made this way.
void set_result(MergeItem& item, const std::string& column, const QVariant& value);
const MergeOption* own_option(const MergeItem& item);  // or nullptr

// Two databases gave the same new number to different things.
struct NumberClash {
    std::string table, column;
    qlonglong number = 0;
    std::vector<int> who;  // sources; -1: the open database
    bool can_change = true;  // false: the program itself uses it for one thing
};

struct MergePlan {
    std::vector<MergeItem> items;  // by table; the items of one row are together
    std::vector<NumberClash> clashes;  // only known with a base
    QStringList notes;  // what is not covered
};

// By table, the rows with one of these numbers in a column that is part of their key.
struct TouchedRows { std::string column; std::set<qlonglong> numbers; bool all = false; };
using Touched = std::map<std::string, TouchedRows>;

// base: a path, or empty. text: the open game text, if it is to be compared as well, and
// base_text the locale.xml it was made from, or empty. touched: what the sources change,
// if that is known; nothing else is compared then. Throws DbError.
MergePlan plan_merge(DbManager& mine, const std::string& base, const std::vector<MergeSource>& sources, const NewNumbers& numbers = {},
                     const LocaleFile* text = nullptr, const QString& base_text = {}, const Touched* touched = nullptr);

// `given` and a number for each clash: the next one above that no database uses. The open
// database, or else the first source, keeps its own.
NewNumbers new_numbers(DbManager& mine, const std::vector<MergeSource>& sources, const std::vector<NumberClash>& clashes, NewNumbers given = {});

// Every table and column whose number is what other rows refer to a thing by.
std::vector<std::pair<std::string, std::string>> numbered_things();
std::set<qlonglong> numbers_of(DbManager& db, const std::string& table, const std::string& column);  // above 0
// The table of such a thing and those with rows that belong to it alone, with the column that has
// its number. columns: the tables there are.
std::vector<std::pair<std::string, std::string>> rows_of_thing(const std::string& table, const std::map<std::string, std::vector<std::string>>& columns);

// Every conflict nobody decided yet: the last source with a change of its own wins. Returns how many.
int decide_by_order(MergePlan& plan);

// Make the chosen changes. Returns how many rows changed.
int apply_merge(Batch& batch, const MergePlan& plan);

} // namespace resource_manager
