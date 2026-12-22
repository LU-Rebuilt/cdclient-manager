#pragma once
// loot_manager_panel.h — Top-level "Loot & Vendors" tab.
//
// Contains three sub-tabs:
//   1. Loot Matrices  — LootMatrix/LootTable/RarityTable editor
//   2. Vendors        — VendorComponent browser + stock editor
//   3. Objects        — Enemy/NPC/Smashable/Package drop table browser

#include "core/db_manager.h"
#include "loot_panel.h"
#include "vendor_panel.h"
#include "object_loot_panel.h"

#include <QWidget>
#include <QTabWidget>
#include <QUndoStack>

namespace cdclient_manager {

class LootManagerPanel : public QWidget {
    Q_OBJECT
public:
    explicit LootManagerPanel(DbManager& db, QUndoStack* undo_stack, QWidget* parent = nullptr);

    void reload();

signals:
    void status_message(const QString& msg);

private:
    LootPanel*       loot_panel_;
    VendorPanel*     vendor_panel_;
    ObjectLootPanel* object_panel_;
    QTabWidget*      tabs_;

    // Navigate to the Loot Matrices sub-tab and select a specific LMI
    void navigate_to_loot_matrix(int lmi);
};

} // namespace cdclient_manager
