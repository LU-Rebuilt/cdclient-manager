#pragma once
// table_view_panel.h — Panel for browsing and editing a single CDClient table.
//
// Provides:
//   - Table selector (left list)
//   - Search/filter bar
//   - Editable QTableView backed by TableModel
//   - Undo/redo support via QUndoStack (EditCellCommand)
//   - Status bar showing row count and FK violation count

#include "core/db_manager.h"
#include "core/table_model.h"

#include <QWidget>
#include <QTableView>
#include <QListWidget>
#include <QLineEdit>
#include <QLabel>
#include <QSplitter>
#include <QUndoStack>

namespace cdclient_manager {

class TableViewPanel : public QWidget {
    Q_OBJECT
public:
    explicit TableViewPanel(DbManager& db, QUndoStack* undo_stack,
                            QWidget* parent = nullptr);

    // Reload the table list from the database.
    void refresh_table_list();

    // Switch to a specific table.
    void load_table(const std::string& table);
    void reload() { model_->reload(); }

signals:
    void status_message(const QString& msg);

private slots:
    void on_table_selected(QListWidgetItem* item);
    void on_filter_changed(const QString& text);
    void on_cell_edit_error(const QString& msg);

private:
    DbManager& db_;
    QUndoStack* undo_stack_;
    TableModel* model_;

    QListWidget* table_list_;
    QLineEdit* filter_edit_;
    QTableView* table_view_;
    QLabel* row_count_label_;
};

} // namespace cdclient_manager
