#include "bulk.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

namespace cdclient_manager {

namespace {

double number_in(const QString& text) {
    bool ok = false;
    const double n = text.trimmed().toDouble(&ok);
    // A comma could mean a thousand or a decimal: better to ask than to guess in many rows
    if (!ok || !std::isfinite(n)) throw DbError("\"" + text.toStdString() + "\" is not a number. Write 1500 or 1.5, without commas");
    return n;
}

QVariant fitting(const ColumnInfo& column, double n, const QString& label) {
    if (column.kind != ColumnInfo::Kind::Integer) {
        if (std::abs(n) > static_cast<double>(std::numeric_limits<float>::max())) throw DbError(label.toStdString() + ": the result is too large");
        return static_cast<double>(static_cast<float>(n));  // as the game stores it
    }
    const double whole = std::round(n);
    const double limit = column.size == ColumnInfo::Size::Int64 ? 9.0e18 : 2147483647.0;
    if (column.size == ColumnInfo::Size::Bool ? whole != 0 && whole != 1 : std::abs(whole) > limit)
        throw DbError(label.toStdString() + ": the result " + QString::number(whole, 'f', 0).toStdString() + " does not fit the column");
    return static_cast<qlonglong>(whole);
}

} // namespace

BulkPlan plan_bulk(DbManager& db, const std::vector<BulkRow>& rows, const std::string& column, const BulkOperation& op) {
    using Kind = BulkOperation::Kind;
    BulkPlan plan;
    plan.column = column;
    if (rows.empty()) return plan;
    const auto columns = db.columns(rows.front().table);
    const auto info = std::find_if(columns.begin(), columns.end(), [&](const ColumnInfo& c) { return c.name == column; });
    if (info == columns.end()) throw DbError("There is no column " + column + " in " + rows.front().table);
    const bool number = info->kind == ColumnInfo::Kind::Integer || info->kind == ColumnInfo::Kind::Real;
    const bool calculates = op.kind == Kind::Add || op.kind == Kind::Multiply;
    if (calculates && !number) throw DbError(column + " holds text: it cannot be calculated with");
    if (op.kind == Kind::Replace && number) throw DbError(column + " holds numbers: there is no text to replace");
    if (op.kind == Kind::Replace && op.value.isEmpty()) throw DbError("What should be replaced?");
    if (op.least && op.most && *op.least > *op.most) throw DbError("The lowest result is above the highest one");
    const double with = calculates ? number_in(op.value) : 0;
    const QVariant fixed = op.kind == Kind::Set ? DbManager::from_text(*info, op.value) : QVariant();

    std::map<int64_t, QVariant> now;  // the whole column at once: a table can have 200,000 rows
    db.query("SELECT rowid, " + DbManager::quoted(column) + " FROM " + DbManager::quoted(rows.front().table) + ";",
             [&](sqlite3_stmt* s) { now.emplace_hint(now.end(), sqlite3_column_int64(s, 0), db.value(s, 1)); });
    std::set<int64_t> seen;
    for (const BulkRow& row : rows) {
        if (row.table != rows.front().table) throw DbError("The rows are of different tables");
        if (!seen.insert(row.rowid).second) continue;
        const auto known = now.find(row.rowid);
        if (known == now.end()) continue;
        const QVariant& before = known->second;
        QVariant after = fixed;
        if (calculates) {
            if (!before.isValid()) {
                ++plan.unset;
                continue;
            }
            double n = op.kind == Kind::Add ? before.toDouble() + with : before.toDouble() * with;
            if (op.least) n = std::max(n, *op.least);
            if (op.most) n = std::min(n, *op.most);
            after = fitting(*info, n, row.label);
        } else if (op.kind == Kind::Replace) {
            if (!before.isValid()) {
                ++plan.unset;
                continue;
            }
            after = before.toString().replace(op.value, op.with, Qt::CaseSensitive);
        }
        const bool same = before.isValid() == after.isValid() && (!before.isValid() || DbManager::display(before) == DbManager::display(after));
        if (same) ++plan.same;
        else plan.changes.push_back({row, before, after});
    }
    return plan;
}

bool apply_bulk(Editor& editor, const BulkPlan& plan, const QString& name) {
    if (plan.changes.empty()) return false;
    return editor.run(name, [&](Batch& b) {
        for (const BulkChange& c : plan.changes) b.set(c.row.table, c.row.rowid, plan.column, c.after);
    });
}

} // namespace cdclient_manager
