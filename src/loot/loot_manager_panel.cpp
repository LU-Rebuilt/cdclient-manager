#include "loot_manager_panel.h"

#include <QVBoxLayout>

namespace cdclient_manager {

LootManagerPanel::LootManagerPanel(Editor& editor, Names& names, QWidget* parent)
    : QWidget(parent) {

    loot_panel_   = new LootPanel(editor, names, this);
    vendor_panel_ = new VendorPanel(editor, this);
    object_panel_ = new ObjectLootPanel(editor, this);
    simulator_    = new SimulatorPanel(editor.db(), names, this);

    tabs_ = new QTabWidget;
    tabs_->addTab(loot_panel_,   "Loot Matrices");
    tabs_->addTab(vendor_panel_, "Vendors");
    tabs_->addTab(object_panel_, "Objects && Enemies");
    tabs_->addTab(simulator_,    "Try it");
    connect(simulator_, &SimulatorPanel::open_record, this, &LootManagerPanel::open_record);

    connect(loot_panel_,   &LootPanel::status_message,
            this, &LootManagerPanel::status_message);
    connect(vendor_panel_, &VendorPanel::status_message,
            this, &LootManagerPanel::status_message);
    connect(object_panel_, &ObjectLootPanel::status_message,
            this, &LootManagerPanel::status_message);

    // Cross-panel navigation: clicking "Open in Loot Editor" from Vendor/Object
    // switches to the Loot Matrices sub-tab and selects the right matrix.
    connect(vendor_panel_, &VendorPanel::navigate_to_loot_matrix,
            this, &LootManagerPanel::navigate_to_loot_matrix);
    connect(object_panel_, &ObjectLootPanel::navigate_to_loot_matrix,
            this, &LootManagerPanel::navigate_to_loot_matrix);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs_);
}

void LootManagerPanel::reload() {
    loot_panel_->reload();
    vendor_panel_->reload();
    object_panel_->reload();
    simulator_->reload();
}

void LootManagerPanel::try_object(qlonglong object) {
    tabs_->setCurrentWidget(simulator_);
    if (simulator_->set_object(object)) simulator_->run();
}

void LootManagerPanel::navigate_to_loot_matrix(int lmi) {
    tabs_->setCurrentWidget(loot_panel_);
    // Select the matrix in the list by scanning for matching UserRole data
    auto* list = loot_panel_->findChild<QTreeWidget*>();
    if (!list) return;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
        auto* item = list->topLevelItem(i);
        if (item->data(0, Qt::UserRole).toInt() == lmi) {
            list->setCurrentItem(item);
            list->scrollToItem(item);
            break;
        }
    }
}

} // namespace cdclient_manager
