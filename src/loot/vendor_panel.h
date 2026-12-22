#pragma once
// vendor_panel.h — Browse and edit vendor objects.
//
// Left:   Vendor list (object name, LootMatrixIndex, buy/sell scalars)
// Right:  Editable fields for selected vendor + inline item stock
//         (shows items from VendorComponent.LootMatrixIndex)

#include "core/db_manager.h"

#include <QVariant>
#include <QWidget>
#include <array>
#include <QTreeWidget>
#include <QTableWidget>
#include <QLineEdit>
#include <QLabel>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QPushButton>
#include <QUndoStack>

namespace cdclient_manager {

class VendorPanel : public QWidget {
    Q_OBJECT
public:
    explicit VendorPanel(DbManager& db, QUndoStack* undo_stack, QWidget* parent = nullptr);

    void reload();

signals:
    void status_message(const QString& msg);
    // Emitted when user wants to jump to a LootMatrix in the Loot tab
    void navigate_to_loot_matrix(int loot_matrix_index);

private slots:
    void on_vendor_selected();
    void on_save_vendor();
    void on_filter_changed(const QString& text);

private:
    void populate_vendor_list();
    void populate_vendor_stock(int loot_matrix_index);

    DbManager& db_;
    QUndoStack* undo_stack_;
    void remember_shown();
    std::array<QVariant, 4> shown_;  // what the four boxes showed when loaded or saved


    QLineEdit*   filter_edit_;
    QTreeWidget* vendor_list_;

    // Detail panel
    QLabel*          detail_label_;
    QSpinBox*        lmi_spin_;
    QDoubleSpinBox*  buy_spin_;
    QDoubleSpinBox*  sell_spin_;
    QDoubleSpinBox*  refresh_spin_;
    QPushButton*     open_lmi_btn_ = nullptr;

    // Stock view (read-only, items from the LootMatrix)
    QTableWidget* stock_table_;

    int current_vendor_id_ = -1;
    bool loading_ = false;
};

} // namespace cdclient_manager
