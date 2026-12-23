#pragma once
// table_view_panel.h — browse and edit any CDClient table: filter, sort, add, duplicate and
// delete rows, and follow what a cell refers to.

#include "core/table_model.h"
#include "bulk_dialog.h"

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTableView>
#include <QWidget>

namespace cdclient_manager {

class TableViewPanel : public QWidget {
    Q_OBJECT
public:
    TableViewPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    void refresh_table_list();
    // Every row, or those where `where` holds; `why` says which these are.
    void load_table(const std::string& table, const std::string& where = "", const QString& why = {});
    void show_row(const std::string& table, int64_t rowid);
    void reload() { model_->reload(); }

    // Every column, for the selected rows, or all shown when fewer than two are selected.
    std::vector<BulkDialog::Column> bulk_columns() const;
    TableModel* model() const { return model_; }
    QTableView* view() const { return table_view_; }

public slots:
    void add_row();
    void duplicate_rows();
    void delete_rows();
    void change_many();

signals:
    void status_message(const QString& msg);

private:
    void on_filter_changed(const QString& text);
    void context_menu(const QPoint& pos);
    void update_count();
    std::vector<int64_t> selected_rowids() const;
    void select_rowids(const std::vector<int64_t>& rowids);

    Editor& editor_;
    Names& names_;
    DbManager& db_;
    TableModel* model_;
    std::string shown_where_;  // besides the filter
    QString why_;

    QLineEdit* table_filter_;
    QListWidget* table_list_;
    QLineEdit* filter_edit_;
    QTableView* table_view_;
    QLabel* row_count_label_;
};

} // namespace cdclient_manager
