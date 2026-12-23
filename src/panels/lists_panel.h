#pragma once
// lists_panel.h — the ready-made lists of core/lists.h: filter, sort, save as .csv, and open
// what a row is about.

#include "core/editor.h"
#include "core/lists.h"
#include "bulk_dialog.h"

#include <QAbstractTableModel>
#include <QLabel>
#include <QLineEdit>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QTreeWidget>
#include <QWidget>

namespace cdclient_manager {

class ListModel : public QAbstractTableModel {
    Q_OBJECT
public:
    using QAbstractTableModel::QAbstractTableModel;
    void set(ListRows list);
    const ListRows& list() const { return list_; }

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    // Qt::UserRole is the stored value; invalid = NULL.
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

private:
    ListRows list_;
};

// NULLs first, then numbers, then text.
class ListOrder : public QSortFilterProxyModel {
    Q_OBJECT
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    bool lessThan(const QModelIndex& a, const QModelIndex& b) const override;
};

class ListsPanel : public QWidget {
    Q_OBJECT
public:
    ListsPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    // Read again when it is next looked at.
    void reload();
    void show_list(int index);  // of lists()
    void filter(const QString& text);
    const QSortFilterProxyModel& rows() const { return *order_; }
    // What is shown, in its order. Throws DbError.
    void save_csv(const QString& path) const;
    // The columns of this list that can be changed for many rows: the selected ones, or all shown.
    std::vector<BulkDialog::Column> bulk_columns() const;
    // What the row is about, or the thing the clicked cell refers to.
    void open_at(const QModelIndex& shown);

signals:
    void status_message(const QString& msg);
    void open_record(const std::string& table, qlonglong key);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void read();
    void update_count();
    void context_menu(const QPoint& pos);
    void change_many();
    std::pair<std::string, qlonglong> meant_by(const QModelIndex& shown) const;

    Editor& editor_;
    Names& names_;
    int current_ = 0;
    bool stale_ = true;

    ListModel* model_;
    ListOrder* order_;
    QTreeWidget* choice_;
    QLabel *about_, *count_;
    QLineEdit* filter_;
    QTableView* view_;
    QPushButton* many_;
};

} // namespace cdclient_manager
