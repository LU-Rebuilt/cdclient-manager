#pragma once
// object_loot_panel.h — Browse enemies, smashables, NPCs, and packages by loot.
//
// Shows all Objects that have a LootMatrixIndex (via DestructibleComponent or
// PackageComponent), with their full drop table displayed on selection.
// Allows reassigning an object's LootMatrixIndex.
//
// Filter by type: Enemies, NPCs, Smashables, Packages.

#include "core/editor.h"

#include <QWidget>
#include <QTreeWidget>
#include <QTableWidget>
#include <QLineEdit>
#include <QComboBox>
#include <QLabel>
#include <QSpinBox>

namespace resource_manager {

class ObjectLootPanel : public QWidget {
    Q_OBJECT
public:
    explicit ObjectLootPanel(Editor& editor, QWidget* parent = nullptr);

    void reload();

signals:
    void status_message(const QString& msg);
    void navigate_to_loot_matrix(int loot_matrix_index);

private slots:
    void on_object_selected();
    void on_type_filter_changed(int index);
    void on_filter_changed(const QString& text);
    void on_assign_lmi();

private:
    void populate_object_list();
    void populate_drop_table(int loot_matrix_index, int currency_index);

    DbManager& db_;
    Editor& editor_;

    QLineEdit*   search_edit_;
    QComboBox*   type_combo_;   // All / Enemies / NPCs / Smashables / Packages
    QTreeWidget* object_list_;

    // Right
    QLabel*       detail_label_;
    QLabel*       lmi_label_;
    QSpinBox*     lmi_spin_;
    QSpinBox*     currency_spin_;
    QTableWidget* drop_table_;  // full flattened drop table with rarity %

    int current_component_id_ = -1;
    int loaded_lmi_ = 0, loaded_currency_ = 0;  // as stored; 0 = none
    QString current_source_table_; // "DestructibleComponent" or "PackageComponent"
    bool loading_ = false;
};

} // namespace resource_manager
