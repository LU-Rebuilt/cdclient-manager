#pragma once
// table_model.h — QAbstractTableModel backed by a live SQLite query.
//
// Loads a full table (or filtered view) into memory for display.  Editing a
// cell issues a direct UPDATE and reloads the affected row.  FK constraints
// enforced by SQLite will cause the edit to fail gracefully with an error message.

#include "db_manager.h"

#include <QAbstractTableModel>
#include <QString>
#include <QVariant>
#include <vector>
#include <string>

namespace cdclient_manager {

class TableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit TableModel(DbManager& db, QObject* parent = nullptr);

    // Load all rows from `table`, optionally filtered by WHERE clause.
    void load(const std::string& table, const std::string& where_clause = "");
    void reload();

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;

    const std::string& current_table() const { return table_; }

signals:
    void edit_error(const QString& message);

private:
    DbManager& db_;
    std::string table_;
    std::string where_;
    std::vector<std::string> columns_;
    std::vector<std::vector<std::string>> rows_;  // all values as text
    int pk_col_ = -1;  // column index of rowid/INTEGER PRIMARY KEY, or -1
};

} // namespace cdclient_manager
