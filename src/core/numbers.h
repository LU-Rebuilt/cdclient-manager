#pragma once
// numbers.h — which numbers in the database stand for which things, and giving things other ones.

#include "db_manager.h"

#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace resource_manager {

// A table whose number is what other rows refer to a thing by.
struct Parent {
    std::string table, column;
    bool operator<(const Parent& o) const { return std::tie(table, column) < std::tie(o.table, o.column); }
};
const std::set<Parent>& parents();

// BehaviorParameter.value is a number of this table if the parameter has this name. nullptr: a
// plain value. The names mean the same in every behavior that has them.
const char* parameter_parent(const QString& parameter);

// Skills the program itself casts by their number, so they stay what they are.
bool fixed_number(const std::string& table, qlonglong number);

// (source, table, number) to the number it gets instead, there and wherever it is referred to.
using NewNumbers = std::map<std::tuple<int, std::string, qlonglong>, qlonglong>;

// The new numbers of one source.
class Numbers {
public:
    Numbers() = default;
    Numbers(const NewNumbers& all, int source);

    bool empty() const { return to_.empty(); }
    bool has(const std::string& table, qlonglong number) const { return find(table, number) != nullptr; }
    const qlonglong* find(const std::string& table, qlonglong number) const;
    void set(const std::string& table, qlonglong from, qlonglong to) { to_[table][from] = to; }
    const std::map<std::string, std::map<qlonglong, qlonglong>>& all() const { return to_; }

    // One row of a table, with every number that changed
    void change(const std::string& table, const std::vector<std::string>& columns, std::vector<QVariant>& row) const;
    // "Objects_1727_name", with the number of the object it is about
    std::string phrase(const std::string& id) const;

private:
    void one(const std::string& table, QVariant& value) const;
    void list(const std::string& table, QVariant& value) const;
    void firsts(const std::string& table, QVariant& value, int every) const;  // of the parts between commas
    std::map<std::string, std::map<qlonglong, qlonglong>> to_;
};

} // namespace resource_manager
