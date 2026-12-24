#pragma once
// table_model.h — QAbstractTableModel of one CDClient table, or of some of its rows.
//
// Edits go through the Editor, and the model follows every change made there, by whichever
// tab. Tooltips say what a cell refers to.

#include "editor.h"
#include "relations.h"

#include <QAbstractTableModel>

namespace resource_manager {

class TableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    TableModel(Editor& editor, Names& names, QObject* parent = nullptr);

    // Load all rows from `table`, optionally filtered by WHERE clause.
    void load(const std::string& table, const std::string& where_clause = "");
    void reload();

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    // Column -1 is the order in the database. NULLs first, then numbers, then text.
    void sort(int column, Qt::SortOrder order = Qt::AscendingOrder) override;

    // Text as typed. Empty means NULL in a number column, and in a text cell that is NULL.
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
    bool set_null(const QModelIndex& index);

    // The stored value; invalid = NULL.
    QVariant value(const QModelIndex& index) const { return rows_[index.row()].cells[index.column()]; }
    int64_t rowid(int row) const { return rows_[row].rowid; }
    int row_of(int64_t rowid) const;  // -1: not loaded
    const std::string& column(int c) const { return columns_[c].name; }
    const std::string& current_table() const { return table_; }

signals:
    void edit_error(const QString& message);

private:
    struct Row { int64_t rowid; std::vector<QVariant> cells; };

    bool edit(const QModelIndex& index, const QVariant& value);
    void follow(const std::vector<Change>& changes);
    void sort_rows();

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    std::string table_;
    std::string where_;
    std::vector<ColumnInfo> columns_;
    std::vector<Row> rows_;
    int sort_column_ = -1;
    Qt::SortOrder sort_order_ = Qt::AscendingOrder;
};

} // namespace resource_manager
