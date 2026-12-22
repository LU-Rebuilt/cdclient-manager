#include "table_model.h"
#include "undo_commands.h"

#include <QColor>

namespace cdclient_manager {

// The fewest digits that give the same number again. FDB numbers are 32-bit floats.
static QString number_text(double value) {
    const bool is_float = static_cast<double>(static_cast<float>(value)) == value;
    for (int digits = 6; digits < 17; ++digits) {
        const QString text = QString::number(value, 'g', digits);
        if (is_float ? text.toFloat() == static_cast<float>(value) : text.toDouble() == value) return text;
    }
    return QString::number(value, 'g', 17);
}

TableModel::TableModel(DbManager& db, QUndoStack* undo_stack, QObject* parent)
    : QAbstractTableModel(parent), db_(db), undo_stack_(undo_stack) {}

void TableModel::load(const std::string& table, const std::string& where_clause) {
    table_ = table;
    where_ = where_clause;
    reload();
}

void TableModel::reload() {
    if (table_.empty() || !db_.is_open()) return;

    beginResetModel();
    columns_.clear();
    rows_.clear();

    try {
        db_.query("PRAGMA table_info(" + DbManager::quoted(table_) + ");", [&](sqlite3_stmt* s) {
            const QString type = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s, 2))).toUpper();
            const Kind kind = type.contains("INT") ? Kind::Integer
                            : type.contains("REAL") ? Kind::Real
                            : type.contains("TEXT") ? Kind::Text : Kind::Other;
            columns_.push_back({reinterpret_cast<const char*>(sqlite3_column_text(s, 1)), kind});
        });

        std::string sql = "SELECT rowid, * FROM " + DbManager::quoted(table_);
        if (!where_.empty()) sql += " WHERE " + where_;

        db_.query(sql, [&](sqlite3_stmt* s) {
            Row row;
            row.rowid = sqlite3_column_int64(s, 0);
            const int count = sqlite3_column_count(s);
            row.cells.reserve(count - 1);
            for (int i = 1; i < count; ++i) {
                switch (sqlite3_column_type(s, i)) {
                    case SQLITE_NULL: row.cells.emplace_back(); break;
                    case SQLITE_INTEGER: row.cells.emplace_back(static_cast<qlonglong>(sqlite3_column_int64(s, i))); break;
                    case SQLITE_FLOAT: row.cells.emplace_back(sqlite3_column_double(s, i)); break;
                    case SQLITE_BLOB:
                        row.cells.emplace_back(QByteArray(static_cast<const char*>(sqlite3_column_blob(s, i)), sqlite3_column_bytes(s, i)));
                        break;
                    default:
                        row.cells.emplace_back(QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s, i)), sqlite3_column_bytes(s, i)));
                }
            }
            rows_.push_back(std::move(row));
        });
    } catch (const DbError& e) {
        rows_.clear();
        endResetModel();
        emit edit_error(QString::fromUtf8(e.what()));
        return;
    }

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
    const QVariant v = value(index);
    if (role == Qt::ForegroundRole) return v.isValid() ? QVariant() : QVariant(QColor(Qt::gray));
    if (role != Qt::DisplayRole && role != Qt::EditRole) return {};
    if (!v.isValid()) return role == Qt::DisplayRole ? "NULL" : "";
    if (v.typeId() == QMetaType::Double) return number_text(v.toDouble());
    if (v.typeId() == QMetaType::QByteArray) return QString("(%1 bytes)").arg(v.toByteArray().size());
    return v.toString();
}

QVariant TableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole) return {};
    if (orientation == Qt::Horizontal)
        return QString::fromStdString(columns_[section].name);
    return section + 1;
}

Qt::ItemFlags TableModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) return Qt::NoItemFlags;
    Qt::ItemFlags f = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (value(index).typeId() != QMetaType::QByteArray) f |= Qt::ItemIsEditable;
    return f;
}

bool TableModel::setData(const QModelIndex& index, const QVariant& typed, int role) {
    if (role != Qt::EditRole || !index.isValid() || !(flags(index) & Qt::ItemIsEditable)) return false;

    const QString text = typed.toString();
    if (text == data(index, Qt::EditRole).toString()) return true;  // left as it was

    const Column& column = columns_[index.column()];
    QVariant value;
    bool ok = true;
    if (column.kind == Kind::Integer || column.kind == Kind::Real) {
        const QString number = text.trimmed();
        if (!number.isEmpty())
            value = column.kind == Kind::Integer ? QVariant(number.toLongLong(&ok)) : QVariant(number.toDouble(&ok));
    } else {
        value = text;
    }
    if (!ok) {
        emit edit_error(QString("%1 is not a %2. %3 was not changed.")
            .arg(text, column.kind == Kind::Integer ? "whole number" : "number", QString::fromStdString(column.name)));
        return false;
    }
    return edit(index, value);
}

bool TableModel::set_null(const QModelIndex& index) {
    if (!index.isValid() || !(flags(index) & Qt::ItemIsEditable)) return false;
    return !value(index).isValid() || edit(index, {});
}

bool TableModel::edit(const QModelIndex& index, const QVariant& new_value) {
    const Row& row = rows_[index.row()];
    const std::string& column = columns_[index.column()].name;
    const QVariant old_value = value(index);
    try {
        write_cell(table_, row.rowid, column, new_value);
    } catch (const DbError& e) {
        emit edit_error(QString::fromUtf8(e.what()));
        return false;
    }
    undo_stack_->push(new EditCellCommand(this, table_, row.rowid, column, old_value, new_value));
    return true;
}

void TableModel::write_cell(const std::string& table, int64_t rowid, const std::string& column, const QVariant& value) {
    const int changed = db_.run("UPDATE " + DbManager::quoted(table) + " SET " + DbManager::quoted(column) +
                                " = ? WHERE rowid = ?;", {value, static_cast<qlonglong>(rowid)});
    if (changed != 1) throw DbError("The row is no longer in " + table + ". Load the table again.");

    if (table != table_) return;
    for (size_t r = 0; r < rows_.size(); ++r) {
        if (rows_[r].rowid != rowid) continue;
        for (size_t c = 0; c < columns_.size(); ++c) {
            if (columns_[c].name != column) continue;
            rows_[r].cells[c] = value;
            const QModelIndex at = index(static_cast<int>(r), static_cast<int>(c));
            emit dataChanged(at, at);
        }
    }
}

} // namespace cdclient_manager
