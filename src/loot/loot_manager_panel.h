#pragma once
// loot_manager_panel.h — Top-level "Loot & Vendors" tab.
//
// Contains four sub-tabs:
//   1. Loot Matrices  — LootMatrix/LootTable/RarityTable editor
//   2. Vendors        — VendorComponent browser + stock editor
//   3. Objects        — Enemy/NPC/Smashable/Package drop table browser
//   4. Try it         — drops loot thousands of times and counts it

#include "core/editor.h"
#include "loot_panel.h"
#include "vendor_panel.h"
#include "object_loot_panel.h"
#include "simulator_panel.h"

#include <QWidget>
#include <QTabWidget>

namespace resource_manager {

class LootManagerPanel : public QWidget {
    Q_OBJECT
public:
    LootManagerPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    void reload();
    void try_object(qlonglong object);  // in the simulator, at once

signals:
    void status_message(const QString& msg);
    void open_record(const std::string& table, qlonglong key);

private:
    LootPanel*       loot_panel_;
    VendorPanel*     vendor_panel_;
    ObjectLootPanel* object_panel_;
    SimulatorPanel*  simulator_;
    QTabWidget*      tabs_;

    // Navigate to the Loot Matrices sub-tab and select a specific LMI
    void navigate_to_loot_matrix(int lmi);
};

} // namespace resource_manager
