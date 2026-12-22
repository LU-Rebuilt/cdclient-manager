#pragma once
// table_model.h — QAbstractTableModel backed by a live SQLite query.
//
// Loads a full table (or filtered view) into memory for display. Rows are edited by their
// rowid, because CDClient tables have no primary key and may hold NULLs and duplicates.
// Edits go through the undo stack. An edit the database refuses, or a value that does not
// fit the column, is reported and leaves the cell as it was.

#include "db_manager.h"

#include <QAbstractTableModel>
#include <QString>
#include <QUndoStack>
#include <QVariant>
#include <vector>
#include <string>

namespace cdclient_manager {

class TableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    TableModel(DbManager& db, QUndoStack* undo_stack, QObject* parent = nullptr);

    // Load all rows from `table`, optionally filtered by WHERE clause.
    void load(const std::string& table, const std::string& where_clause = "");
    void reload();

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    // Text as typed. Empty means NULL in a number column, and in a text cell that is NULL.
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
    bool set_null(const QModelIndex& index);

    // Write one cell and show it if its row is loaded. Throws DbError. For EditCellCommand.
    void write_cell(const std::string& table, int64_t rowid, const std::string& column, const QVariant& value);

    // The stored value; invalid = NULL.
    QVariant value(const QModelIndex& index) const { return rows_[index.row()].cells[index.column()]; }
    const std::string& current_table() const { return table_; }

signals:
    void edit_error(const QString& message);

private:
    enum class Kind { Integer, Real, Text, Other };
    struct Column { std::string name; Kind kind; };
    struct Row { int64_t rowid; std::vector<QVariant> cells; };

    bool edit(const QModelIndex& index, const QVariant& value);

    DbManager& db_;
    QUndoStack* undo_stack_;
    std::string table_;
    std::string where_;
    std::vector<Column> columns_;
    std::vector<Row> rows_;
};

} // namespace cdclient_manager
