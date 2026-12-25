#include "table_model.h"
#include "columns.h"

#include <QColor>
#include <algorithm>

namespace resource_manager {

TableModel::TableModel(Editor& editor, Names& names, QObject* parent)
    : QAbstractTableModel(parent), editor_(editor), db_(editor.db()), names_(names) {
    connect(&editor_, &Editor::changed, this, &TableModel::follow);
}

void TableModel::load(const std::string& table, const std::string& where_clause) {
    if (table != table_) sort_column_ = -1;
    table_ = table;
    where_ = where_clause;
    reload();
}

void TableModel::reload() {
    if (table_.empty() || !db_.is_open()) return;

    beginResetModel();
    columns_.clear();
    rows_.clear();
    QString error;
    try {
        columns_ = db_.columns(table_);
        std::string sql = "SELECT rowid, * FROM " + DbManager::quoted(table_);
        if (!where_.empty()) sql += " WHERE " + where_;
        db_.query(sql, [&](sqlite3_stmt* s) {
            Row row{sqlite3_column_int64(s, 0), {}};
            const int count = sqlite3_column_count(s);
            row.cells.reserve(count - 1);
            for (int i = 1; i < count; ++i) row.cells.push_back(db_.value(s, i));
            rows_.push_back(std::move(row));
        });
        sort_rows();
    } catch (const DbError& e) {
        rows_.clear();
        error = QString::fromUtf8(e.what());
    }
    endResetModel();
    if (!error.isEmpty()) emit edit_error(error);
}

int TableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int TableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(columns_.size());
}

int TableModel::row_of(int64_t rowid) const {
    const auto it = std::find_if(rows_.begin(), rows_.end(), [&](const Row& r) { return r.rowid == rowid; });
    return it == rows_.end() ? -1 : static_cast<int>(it - rows_.begin());
}

QVariant TableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    const QVariant v = value(index);
    switch (role) {
        case Qt::DisplayRole: return v.isValid() ? DbManager::display(v) : "NULL";
        case Qt::EditRole: return DbManager::display(v);
        case Qt::ForegroundRole: return v.isValid() ? QVariant() : QVariant(QColor(Qt::gray));
        case Qt::ToolTipRole: {
            QString meaning = names_.meaning(table_, columns_[index.column()].name, v);
            if (meaning.isEmpty()) meaning = value_meaning(table_, columns_[index.column()].name, v);
            return meaning.isEmpty() ? QVariant() : QVariant(meaning);
        }
        default: return {};
    }
}

QVariant TableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation == Qt::Vertical) return role == Qt::DisplayRole ? QVariant(section + 1) : QVariant();
    const std::string& name = columns_[section].name;
    if (role == Qt::DisplayRole) return QString::fromStdString(name);
    if (role == Qt::ToolTipRole) {
        if (const QString help = help_text(table_, name); !help.isEmpty()) return help;
        if (const Relation* r = relation_of(table_, name)) return QString("Refers to %1.%2").arg(r->parent, r->parent_column);
    }
    return {};
}

Qt::ItemFlags TableModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) return Qt::NoItemFlags;
    Qt::ItemFlags f = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (value(index).typeId() != QMetaType::QByteArray) f |= Qt::ItemIsEditable;
    return f;
}

static bool less(const QVariant& a, const QVariant& b) {
    auto rank = [](const QVariant& v) {
        if (!v.isValid()) return 0;
        return v.typeId() == QMetaType::LongLong || v.typeId() == QMetaType::Double ? 1 : 2;
    };
    const int ra = rank(a), rb = rank(b);
    if (ra != rb) return ra < rb;
    if (ra == 1) {
        if (a.typeId() == QMetaType::LongLong && b.typeId() == QMetaType::LongLong) return a.toLongLong() < b.toLongLong();
        return a.toDouble() < b.toDouble();
    }
    return ra == 2 && a.toString().compare(b.toString(), Qt::CaseInsensitive) < 0;
}

void TableModel::sort_rows() {
    if (sort_column_ < 0 || sort_column_ >= static_cast<int>(columns_.size())) {
        std::sort(rows_.begin(), rows_.end(), [](const Row& a, const Row& b) { return a.rowid < b.rowid; });
        return;
    }
    const int c = sort_column_;
    if (sort_order_ == Qt::AscendingOrder)
        std::stable_sort(rows_.begin(), rows_.end(), [c](const Row& a, const Row& b) { return less(a.cells[c], b.cells[c]); });
    else
        std::stable_sort(rows_.begin(), rows_.end(), [c](const Row& a, const Row& b) { return less(b.cells[c], a.cells[c]); });
}

void TableModel::sort(int column, Qt::SortOrder order) {
    if (column == sort_column_ && order == sort_order_) return;
    sort_column_ = column;
    sort_order_ = order;
    emit layoutAboutToBeChanged();
    const QModelIndexList old = persistentIndexList();
    std::vector<int64_t> ids;
    for (const QModelIndex& i : old) ids.push_back(rows_[i.row()].rowid);
    sort_rows();
    QModelIndexList now;
    for (qsizetype i = 0; i < old.size(); ++i) now.append(index(row_of(ids[i]), old[i].column()));
    changePersistentIndexList(old, now);
    emit layoutChanged();
}

bool TableModel::setData(const QModelIndex& index, const QVariant& typed, int role) {
    if (role != Qt::EditRole || !index.isValid() || !(flags(index) & Qt::ItemIsEditable)) return false;

    const QString text = typed.toString();
    if (text == data(index, Qt::EditRole).toString()) return true;  // left as it was
    try {
        return edit(index, DbManager::from_text(columns_[index.column()], text));
    } catch (const DbError& e) {
        emit edit_error(QString::fromUtf8(e.what()));
        return false;
    }
}

bool TableModel::set_null(const QModelIndex& index) {
    if (!index.isValid() || !(flags(index) & Qt::ItemIsEditable)) return false;
    return !value(index).isValid() || edit(index, {});
}

bool TableModel::edit(const QModelIndex& index, const QVariant& new_value) {
    return editor_.set(table_, rows_[index.row()].rowid, columns_[index.column()].name, new_value);
}

void TableModel::follow(const std::vector<Change>& changes) {
    for (const Change& c : changes) {
        if (c.table != table_) continue;
        const int row = row_of(c.rowid);
        if (c.kind == Change::Kind::Delete) {
            if (row < 0) continue;
            beginRemoveRows({}, row, row);
            rows_.erase(rows_.begin() + row);
            endRemoveRows();
        } else if (c.kind == Change::Kind::Insert) {
            if (row >= 0) continue;
            Row added{c.rowid, {}};
            for (const auto& [name, value] : c.after) added.cells.push_back(value);
            const int at = static_cast<int>(rows_.size());
            beginInsertRows({}, at, at);  // at the end, whatever the order, so it can be seen
            rows_.push_back(std::move(added));
            endInsertRows();
        } else if (row >= 0) {
            for (const auto& [name, value] : c.after)
                for (size_t i = 0; i < columns_.size(); ++i)
                    if (columns_[i].name == name) rows_[row].cells[i] = value;
            emit dataChanged(index(row, 0), index(row, static_cast<int>(columns_.size()) - 1));
        }
    }
}

} // namespace resource_manager
