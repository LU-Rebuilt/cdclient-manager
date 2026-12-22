#include "object_loot_panel.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QPushButton>
#include <QHeaderView>
#include <QSplitter>
#include <QMessageBox>
#include <sqlite3.h>

namespace cdclient_manager {

ObjectLootPanel::ObjectLootPanel(DbManager& db, QUndoStack* undo_stack, QWidget* parent)
    : QWidget(parent), db_(db), undo_stack_(undo_stack) {

    // ---- Left --------------------------------------------------------------
    search_edit_ = new QLineEdit;
    search_edit_->setPlaceholderText("Search name or LOT…");
    connect(search_edit_, &QLineEdit::textChanged, this, &ObjectLootPanel::on_filter_changed);

    type_combo_ = new QComboBox;
    type_combo_->addItems({"All types", "Enemies", "NPCs", "Smashables", "Packages"});
    connect(type_combo_, qOverload<int>(&QComboBox::currentIndexChanged),
            this, &ObjectLootPanel::on_type_filter_changed);

    object_list_ = new QTreeWidget;
    object_list_->setHeaderLabels({"Name", "LOT", "Type", "LMI", "Life", "Faction"});
    object_list_->setRootIsDecorated(false);
    object_list_->setSortingEnabled(true);
    object_list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int i = 1; i < 6; ++i)
        object_list_->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    connect(object_list_, &QTreeWidget::itemSelectionChanged,
            this, &ObjectLootPanel::on_object_selected);

    auto* left_widget = new QWidget;
    auto* left_layout = new QVBoxLayout(left_widget);
    left_layout->setContentsMargins(0,0,0,0);
    auto* filter_row = new QHBoxLayout;
    filter_row->addWidget(type_combo_);
    filter_row->addWidget(search_edit_);
    left_layout->addLayout(filter_row);
    left_layout->addWidget(object_list_);

    // ---- Right -------------------------------------------------------------
    detail_label_ = new QLabel("Select an object");
    detail_label_->setStyleSheet("font-weight:bold; font-size:12px;");
    detail_label_->setWordWrap(true);

    lmi_spin_ = new QSpinBox;
    lmi_spin_->setRange(0, 99999);
    lmi_spin_->setToolTip("LootMatrixIndex — what this object drops");

    currency_spin_ = new QSpinBox;
    currency_spin_->setRange(0, 99999);
    currency_spin_->setToolTip("CurrencyIndex — currency drop table (DestructibleComponent only)");

    auto* open_lmi_btn = new QPushButton("Open in Loot Editor →");
    connect(open_lmi_btn, &QPushButton::clicked, this, [this] {
        if (lmi_spin_->value() > 0)
            emit navigate_to_loot_matrix(lmi_spin_->value());
    });

    auto* assign_btn = new QPushButton("Save");
    connect(assign_btn, &QPushButton::clicked, this, &ObjectLootPanel::on_assign_lmi);

    auto* form = new QFormLayout;
    form->addRow("LootMatrixIndex:", lmi_spin_);
    form->addRow("CurrencyIndex:", currency_spin_);

    auto* btn_row = new QHBoxLayout;
    btn_row->addWidget(open_lmi_btn);
    btn_row->addStretch();
    btn_row->addWidget(assign_btn);

    auto* props_box = new QGroupBox("Drop Properties");
    auto* props_layout = new QVBoxLayout(props_box);
    props_layout->addWidget(detail_label_);
    props_layout->addLayout(form);
    props_layout->addLayout(btn_row);

    // Drop table: flattened view of LootMatrix → LootTable + rarity %
    drop_table_ = new QTableWidget(0, 5);
    drop_table_->setHorizontalHeaderLabels(
        {"LOT", "Item Name", "Rarity", "Drop% (of table)", "Mission?"});
    drop_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    drop_table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    drop_table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    drop_table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    drop_table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    drop_table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    drop_table_->setSortingEnabled(true);

    auto* drop_box = new QGroupBox("Drop Table (flattened)");
    auto* drop_layout = new QVBoxLayout(drop_box);
    drop_layout->addWidget(drop_table_);

    auto* right_splitter = new QSplitter(Qt::Vertical);
    right_splitter->addWidget(props_box);
    right_splitter->addWidget(drop_box);
    right_splitter->setSizes({140, 440});

    auto* main_splitter = new QSplitter(Qt::Horizontal);
    main_splitter->addWidget(left_widget);
    main_splitter->addWidget(right_splitter);
    main_splitter->setSizes({320, 620});

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->addWidget(main_splitter);
}

void ObjectLootPanel::reload() {
    if (!db_.is_open()) return;
    loading_ = true;
    current_component_id_ = -1;
    drop_table_->setRowCount(0);
    populate_object_list();
    loading_ = false;
}

void ObjectLootPanel::populate_object_list() {
    object_list_->clear();

    int type_idx = type_combo_->currentIndex();

    // Build the query dynamically based on type filter
    // source: DestructibleComponent (enemies, NPCs, smashables) + PackageComponent
    std::string sql = R"(
        SELECT cr.id AS lot, cr.component_id, 'Destructible' AS src,
            COALESCE(NULLIF(o.displayName,''), o.name, 'LOT '||CAST(cr.id AS TEXT)) AS nm,
            CASE WHEN d.isnpc=1 THEN 'NPC'
                 WHEN d.isSmashable=1 THEN 'Smashable'
                 ELSE 'Enemy' END AS typ,
            COALESCE(d.LootMatrixIndex, 0) AS lmi,
            COALESCE(d.life, 0) AS life,
            COALESCE(d.faction, 0) AS faction
        FROM ComponentsRegistry cr
        JOIN DestructibleComponent d ON d.id=cr.component_id
        LEFT JOIN Objects o ON o.id=cr.id
        WHERE cr.component_type=7
    )";

    if (type_idx == 1) sql += " AND d.isnpc=0 AND d.isSmashable=0 ";
    else if (type_idx == 2) sql += " AND d.isnpc=1 ";
    else if (type_idx == 3) sql += " AND d.isSmashable=1 ";
    else if (type_idx == 4) sql = "SELECT 0,0,'','','',0,0,0 WHERE 0"; // handled separately

    if (type_idx != 4) {
        sql += R"(
        UNION ALL
        SELECT cr.id, cr.component_id, 'Package',
            COALESCE(NULLIF(o.displayName,''), o.name, 'LOT '||CAST(cr.id AS TEXT)),
            'Package',
            COALESCE(p.LootMatrixIndex, 0), 0, 0
        FROM ComponentsRegistry cr
        JOIN PackageComponent p ON p.id=cr.component_id
        LEFT JOIN Objects o ON o.id=cr.id
        WHERE cr.component_type=53
        )";
    } else {
        sql = R"(
        SELECT cr.id, cr.component_id, 'Package',
            COALESCE(NULLIF(o.displayName,''), o.name, 'LOT '||CAST(cr.id AS TEXT)),
            'Package',
            COALESCE(p.LootMatrixIndex, 0), 0, 0
        FROM ComponentsRegistry cr
        JOIN PackageComponent p ON p.id=cr.component_id
        LEFT JOIN Objects o ON o.id=cr.id
        WHERE cr.component_type=53
        )";
    }

    sql += " ORDER BY nm;";

    db_.query(sql, [&](sqlite3_stmt* s) {
        int  lot   = sqlite3_column_int(s, 0);
        int  comp  = sqlite3_column_int(s, 1);
        auto* src_v = sqlite3_column_text(s, 2);
        auto* nm_v  = sqlite3_column_text(s, 3);
        auto* typ_v = sqlite3_column_text(s, 4);
        int  lmi   = sqlite3_column_int(s, 5);
        int  life  = sqlite3_column_int(s, 6);
        int  fac   = sqlite3_column_int(s, 7);

        auto* item = new QTreeWidgetItem(object_list_);
        item->setText(0, nm_v  ? QString::fromUtf8(reinterpret_cast<const char*>(nm_v))  : "");
        item->setText(1, QString::number(lot));
        item->setText(2, typ_v ? QString::fromUtf8(reinterpret_cast<const char*>(typ_v)) : "");
        item->setText(3, lmi > 0 ? QString::number(lmi) : "—");
        item->setText(4, life > 0 ? QString::number(life) : "");
        item->setText(5, fac != 0 ? QString::number(fac) : "");
        item->setData(0, Qt::UserRole, comp);   // component_id
        item->setData(0, Qt::UserRole+1,        // source table
            src_v ? QString::fromUtf8(reinterpret_cast<const char*>(src_v)) : "");
    });

    on_filter_changed(search_edit_->text());
}

void ObjectLootPanel::populate_drop_table(int lmi, int currency_index) {
    drop_table_->setRowCount(0);
    if (lmi <= 0) return;

    // Flatten: for each (LootTable, RarityTable) pair in LootMatrix,
    // show all items with their rarity level
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(), R"(
        SELECT DISTINCT lt.itemid,
            COALESCE(NULLIF(o.displayName,''), o.name, 'LOT '||CAST(lt.itemid AS TEXT)),
            COALESCE(rt_min.rarity, 1) AS rarity,
            lm.percent * 100.0 AS drop_pct,
            lt.MissionDrop
        FROM LootMatrix lm
        JOIN LootTable lt ON lt.LootTableIndex = lm.LootTableIndex
        LEFT JOIN Objects o ON o.id = lt.itemid
        LEFT JOIN (
            SELECT RarityTableIndex, MIN(rarity) AS rarity
            FROM RarityTable GROUP BY RarityTableIndex
        ) rt_min ON rt_min.RarityTableIndex = lm.RarityTableIndex
        WHERE lm.LootMatrixIndex = ?
        ORDER BY rarity, lt.itemid;
    )", -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, lmi);

    drop_table_->setSortingEnabled(false);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int row = drop_table_->rowCount();
        drop_table_->insertRow(row);

        int lot = sqlite3_column_int(stmt, 0);
        auto* nm = sqlite3_column_text(stmt, 1);
        int rarity = sqlite3_column_int(stmt, 2);
        double pct = sqlite3_column_double(stmt, 3);
        int mission = sqlite3_column_int(stmt, 4);

        auto* lot_item = new QTableWidgetItem;
        lot_item->setData(Qt::DisplayRole, lot);
        drop_table_->setItem(row, 0, lot_item);
        drop_table_->setItem(row, 1, new QTableWidgetItem(
            nm ? QString::fromUtf8(reinterpret_cast<const char*>(nm)) : ""));

        static const char* rarity_names[] = {"", "Common", "Uncommon", "Rare", "Ultra-Rare"};
        QString rarity_str = (rarity >= 1 && rarity <= 4)
            ? QString("%1 (%2)").arg(rarity).arg(rarity_names[rarity])
            : QString::number(rarity);
        drop_table_->setItem(row, 2, new QTableWidgetItem(rarity_str));

        auto* pct_item = new QTableWidgetItem;
        pct_item->setData(Qt::DisplayRole, qRound(pct * 100.0) / 100.0);
        drop_table_->setItem(row, 3, pct_item);
        drop_table_->setItem(row, 4, new QTableWidgetItem(mission ? "✓" : ""));
    }
    sqlite3_finalize(stmt);
    drop_table_->setSortingEnabled(true);
}

void ObjectLootPanel::on_object_selected() {
    auto items = object_list_->selectedItems();
    if (items.isEmpty()) return;
    auto* sel = items.first();

    current_component_id_ = sel->data(0, Qt::UserRole).toInt();
    current_source_table_ = sel->data(0, Qt::UserRole+1).toString();

    int lmi = sel->text(3) == "—" ? 0 : sel->text(3).toInt();
    loading_ = true;
    lmi_spin_->setValue(lmi);
    currency_spin_->setEnabled(current_source_table_ == "Destructible");

    // Load full row to get currency index
    int currency_idx = 0;
    if (current_source_table_ == "Destructible") {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_.handle(),
            "SELECT COALESCE(LootMatrixIndex,0), COALESCE(CurrencyIndex,0) "
            "FROM DestructibleComponent WHERE id=?;", -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, current_component_id_);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            lmi = sqlite3_column_int(stmt, 0);
            currency_idx = sqlite3_column_int(stmt, 1);
            lmi_spin_->setValue(lmi);
        }
        sqlite3_finalize(stmt);
    } else {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_.handle(),
            "SELECT COALESCE(LootMatrixIndex,0) FROM PackageComponent WHERE id=?;",
            -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, current_component_id_);
        if (sqlite3_step(stmt) == SQLITE_ROW)
            lmi = sqlite3_column_int(stmt, 0), lmi_spin_->setValue(lmi);
        sqlite3_finalize(stmt);
    }
    currency_spin_->setValue(currency_idx);
    loading_ = false;

    detail_label_->setText(
        QString("%1  (LOT %2)").arg(sel->text(0)).arg(sel->text(1)));
    populate_drop_table(lmi, currency_idx);
}

void ObjectLootPanel::on_assign_lmi() {
    if (current_component_id_ < 0 || !db_.is_open()) return;
    int new_lmi = lmi_spin_->value();
    int new_ci  = currency_spin_->value();

    sqlite3_stmt* stmt = nullptr;
    if (current_source_table_ == "Destructible") {
        sqlite3_prepare_v2(db_.handle(),
            "UPDATE DestructibleComponent SET LootMatrixIndex=?, CurrencyIndex=? WHERE id=?;",
            -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, new_lmi);
        sqlite3_bind_int(stmt, 2, new_ci);
        sqlite3_bind_int(stmt, 3, current_component_id_);
    } else {
        sqlite3_prepare_v2(db_.handle(),
            "UPDATE PackageComponent SET LootMatrixIndex=? WHERE id=?;",
            -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, new_lmi);
        sqlite3_bind_int(stmt, 2, current_component_id_);
    }
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    // Update list item
    auto items = object_list_->selectedItems();
    if (!items.isEmpty())
        items.first()->setText(3, new_lmi > 0 ? QString::number(new_lmi) : "—");

    populate_drop_table(new_lmi, new_ci);
    emit status_message(QString("Saved loot for component id=%1 LMI=%2")
        .arg(current_component_id_).arg(new_lmi));
}

void ObjectLootPanel::on_type_filter_changed(int) {
    populate_object_list();
}

void ObjectLootPanel::on_filter_changed(const QString& text) {
    for (int i = 0; i < object_list_->topLevelItemCount(); ++i) {
        auto* item = object_list_->topLevelItem(i);
        bool match = text.isEmpty()
            || item->text(0).contains(text, Qt::CaseInsensitive)
            || item->text(1).contains(text, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

} // namespace cdclient_manager
