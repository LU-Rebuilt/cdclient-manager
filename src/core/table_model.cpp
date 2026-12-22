#include "table_model.h"

#include <QColor>
#include <sstream>

namespace cdclient_manager {

TableModel::TableModel(DbManager& db, QObject* parent)
    : QAbstractTableModel(parent), db_(db) {}

void TableModel::load(const std::string& table, const std::string& where_clause) {
    table_ = table;
    where_ = where_clause;
    reload();
}

void TableModel::reload() {
    if (table_.empty() || !db_.is_open()) return;

    beginResetModel();

    columns_ = db_.column_names(table_);
    rows_.clear();
    pk_col_ = -1;

    // Detect integer PK column via table_info.
    db_.query("PRAGMA table_info(" + table_ + ");", [&](sqlite3_stmt* s) {
        int col_idx = sqlite3_column_int(s, 0);
        int is_pk   = sqlite3_column_int(s, 5);
        const char* type = reinterpret_cast<const char*>(sqlite3_column_text(s, 2));
        if (is_pk == 1 && type && std::string(type).find("INT") != std::string::npos)
            pk_col_ = col_idx;
    });

    std::string sql = "SELECT * FROM " + table_;
    if (!where_.empty())
        sql += " WHERE " + where_;
    sql += ";";

    db_.query(sql, [&](sqlite3_stmt* s) {
        std::vector<std::string> row;
        int ncols = sqlite3_column_count(s);
        row.reserve(ncols);
        for (int i = 0; i < ncols; ++i) {
            const unsigned char* val = sqlite3_column_text(s, i);
            row.emplace_back(val ? reinterpret_cast<const char*>(val) : "");
        }
        rows_.push_back(std::move(row));
    });

    endResetModel();
}

int TableModel::rowCount(const QModelIndex&) const {
    return static_cast<int>(rows_.size());
}

int TableModel::columnCount(const QModelIndex&) const {
    return static_cast<int>(columns_.size());
}

QVariant TableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    if (role == Qt::DisplayRole || role == Qt::EditRole)
        return QString::fromStdString(rows_[index.row()][index.column()]);
    return {};
}

QVariant TableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole) return {};
    if (orientation == Qt::Horizontal)
        return QString::fromStdString(columns_[section]);
    return section + 1;
}

Qt::ItemFlags TableModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) return Qt::NoItemFlags;
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable;
}

bool TableModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::EditRole || !index.isValid()) return false;

    const std::string& col = columns_[index.column()];
    const std::string new_val = value.toString().toStdString();

    // Determine the WHERE key: rowid if available, else all columns.
    std::string where;
    if (pk_col_ >= 0) {
        where = columns_[pk_col_] + " = '" + rows_[index.row()][pk_col_] + "'";
    } else {
        // Composite key fallback: match every column of the original row.
        std::ostringstream w;
        for (int i = 0; i < (int)columns_.size(); ++i) {
            if (i > 0) w << " AND ";
            w << columns_[i] << " = '" << rows_[index.row()][i] << "'";
        }
        where = w.str();
    }

    std::string sql = "UPDATE " + table_ + " SET " + col + " = ? WHERE " + where + ";";

    try {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &stmt, nullptr);
        sqlite3_bind_text(stmt, 1, new_val.c_str(), -1, SQLITE_TRANSIENT);
        int rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE)
            throw DbError(std::string("update step: ") + sqlite3_errmsg(db_.handle()));
    } catch (const DbError& e) {
        emit edit_error(QString::fromStdString(e.what()));
        return false;
    }

    rows_[index.row()][index.column()] = new_val;
    emit dataChanged(index, index, {Qt::DisplayRole, Qt::EditRole});
    return true;
}

} // namespace cdclient_manager
