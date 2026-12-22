#pragma once
// loot_panel.h — LootMatrix / LootTable / RarityTable editor.
//
// Layout (horizontal splitter):
//   Left:  LootMatrix list (index + inNpcEditor flag) with search
//   Center: LootMatrix rows — each row = (LootTableIndex, RarityTableIndex, percent, minDrop, maxDrop)
//           Rows are editable; add/remove rows supported
//   Right:  Two sub-panels stacked vertically:
//             Top:    Items in the selected LootTable (itemid, name, sortPriority, MissionDrop)
//             Bottom: Rarity breakpoints for the selected RarityTableIndex
//
// All edits write directly to SQLite.  Undo/redo via QUndoStack passed from host.

#include "core/db_manager.h"

#include <QWidget>
#include <QTreeWidget>
#include <QTableWidget>
#include <QLineEdit>
#include <QLabel>
#include <QSplitter>
#include <QUndoStack>

namespace cdclient_manager {

class LootPanel : public QWidget {
    Q_OBJECT
public:
    explicit LootPanel(DbManager& db, QUndoStack* undo_stack, QWidget* parent = nullptr);

    void reload();

signals:
    void status_message(const QString& msg);

private slots:
    void on_matrix_selected();
    void on_matrix_row_selected();
    void on_add_matrix();
    void on_remove_matrix();
    void on_add_matrix_row();
    void on_remove_matrix_row();
    void on_add_loot_item();
    void on_remove_loot_item();
    void on_matrix_cell_changed(int row, int col);
    void on_loot_cell_changed(int row, int col);
    void on_rarity_cell_changed(int row, int col);
    void on_filter_changed(const QString& text);

private:
    void populate_matrix_list();
    void populate_matrix_rows(int loot_matrix_index);
    void populate_loot_table(int loot_table_index);
    void populate_rarity_table(int rarity_table_index);
    QString object_name(int lot);
    // Run one change; on failure say so and return false.
    bool change(const std::string& sql, const std::vector<QVariant>& values);

    DbManager& db_;
    QUndoStack* undo_stack_;

    // Left — matrix list
    QLineEdit*   filter_edit_;
    QTreeWidget* matrix_list_;

    // Center — matrix rows
    QLabel*       matrix_label_;
    QTableWidget* matrix_table_;   // cols: LTI, RTI, percent, min, max, flagID
    int current_matrix_index_ = -1;

    // Right top — loot table items
    QLabel*       loot_label_;
    QTableWidget* loot_table_;    // cols: itemid, name, sortPriority, MissionDrop
    int current_loot_table_index_ = -1;

    // Right bottom — rarity table
    QLabel*       rarity_label_;
    QTableWidget* rarity_table_;  // cols: id, randmax, rarity
    int current_rarity_table_index_ = -1;

    bool loading_ = false; // guard against recursive cell-changed signals
};

} // namespace cdclient_manager
