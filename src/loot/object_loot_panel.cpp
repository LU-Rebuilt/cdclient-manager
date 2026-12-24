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

namespace resource_manager {

ObjectLootPanel::ObjectLootPanel(Editor& editor, QWidget* parent)
    : QWidget(parent), db_(editor.db()), editor_(editor) {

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
    object_list_->sortByColumn(0, Qt::AscendingOrder);
    object_list_->header()->setStretchLastSection(false);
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
    lmi_spin_->setSpecialValueText("none");  // 0, stored as NULL
    lmi_spin_->setToolTip("LootMatrixIndex — what this object drops");

    currency_spin_ = new QSpinBox;
    currency_spin_->setRange(0, 99999);
    currency_spin_->setSpecialValueText("none");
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
    connect(&editor_, &Editor::changed, this, [this](const std::vector<Change>& changes) {
        for (const Change& c : changes)
            if (c.table == "DestructibleComponent" || c.table == "PackageComponent") return on_object_selected();
    });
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
            COALESCE(o.type, '') AS typ,
            COALESCE(d.LootMatrixIndex, 0) AS lmi,
            COALESCE(d.life, 0) AS life,
            COALESCE(d.faction, 0) AS faction
        FROM ComponentsRegistry cr
        JOIN DestructibleComponent d ON d.id=cr.component_id
        LEFT JOIN Objects o ON o.id=cr.id
        WHERE cr.component_type=7
    )";

    if (type_idx == 1) sql += " AND o.type='Enemies' ";
    else if (type_idx == 2) sql += " AND o.type IN ('NPC','UserGeneratedNPCs') ";
    else if (type_idx == 3) sql += " AND o.type='Smashables' ";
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
        const QString src_v = db_.text(s, 2);
        const QString nm_v = db_.text(s, 3);
        const QString typ_v = db_.text(s, 4);
        int  lmi   = sqlite3_column_int(s, 5);
        int  life  = sqlite3_column_int(s, 6);
        int  fac   = sqlite3_column_int(s, 7);

        auto* item = new QTreeWidgetItem(object_list_);
        item->setText(0, nm_v);
        item->setData(1, Qt::DisplayRole, lot);  // a number, so that it sorts as one
        item->setText(2, typ_v);
        item->setText(3, lmi > 0 ? QString::number(lmi) : "—");
        if (life > 0) item->setData(4, Qt::DisplayRole, life);
        item->setText(5, fac != 0 ? QString::number(fac) : "");
        item->setData(0, Qt::UserRole, comp);   // component_id
        item->setData(0, Qt::UserRole+1,        // source table
            src_v);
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
            ic.rarity AS rarity,
            lm.percent * 100.0 AS drop_pct,
            lt.MissionDrop
        FROM LootMatrix lm
        JOIN LootTable lt ON lt.LootTableIndex = lm.LootTableIndex
        LEFT JOIN Objects o ON o.id = lt.itemid
        LEFT JOIN ComponentsRegistry cr ON cr.id = lt.itemid AND cr.component_type = 11
        LEFT JOIN ItemComponent ic ON ic.id = cr.component_id
        WHERE lm.LootMatrixIndex = ?
        ORDER BY rarity, lt.itemid;
    )", -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, lmi);

    drop_table_->setSortingEnabled(false);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int row = drop_table_->rowCount();
        drop_table_->insertRow(row);

        int lot = sqlite3_column_int(stmt, 0);
        const QString nm = db_.text(stmt, 1);
        int rarity = sqlite3_column_int(stmt, 2);
        double pct = sqlite3_column_double(stmt, 3);
        int mission = sqlite3_column_int(stmt, 4);

        auto* lot_item = new QTableWidgetItem;
        lot_item->setData(Qt::DisplayRole, lot);
        drop_table_->setItem(row, 0, lot_item);
        drop_table_->setItem(row, 1, new QTableWidgetItem(
            nm));

        const QString rarity_str = rarity > 0 ? QString::number(rarity) : QString();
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

    int currency_idx = 0, users = 0;
    const bool destructible = current_source_table_ == "Destructible";
    db_.query(destructible
            ? "SELECT COALESCE(LootMatrixIndex,0), COALESCE(CurrencyIndex,0) FROM DestructibleComponent WHERE id=?;"
            : "SELECT COALESCE(LootMatrixIndex,0), 0 FROM PackageComponent WHERE id=?;",
        [&](sqlite3_stmt* s) {
            lmi = sqlite3_column_int(s, 0);
            currency_idx = sqlite3_column_int(s, 1);
        }, {current_component_id_});
    db_.query("SELECT COUNT(*) FROM ComponentsRegistry WHERE component_type=? AND component_id=?;",
        [&](sqlite3_stmt* s) { users = sqlite3_column_int(s, 0); }, {destructible ? 7 : 53, current_component_id_});
    lmi_spin_->setValue(lmi);
    loaded_lmi_ = lmi;
    loaded_currency_ = currency_idx;
    currency_spin_->setValue(currency_idx);
    loading_ = false;

    detail_label_->setText(
        QString("%1  (LOT %2)").arg(sel->text(0), sel->text(1)) +
        (users > 1 ? QString("\nShared: a change here changes %1 objects").arg(users) : QString()));
    populate_drop_table(lmi, currency_idx);
}

void ObjectLootPanel::on_assign_lmi() {
    if (current_component_id_ < 0 || !db_.is_open()) return;
    int new_lmi = lmi_spin_->value();
    int new_ci  = currency_spin_->value();

    // Only what was changed. "none" is NULL, as in the game's data.
    const std::string table = current_source_table_ == "Destructible" ? "DestructibleComponent" : "PackageComponent";
    const auto number = [](int v) { return v > 0 ? QVariant(v) : QVariant(); };
    const bool saved = editor_.run("Edit " + QString::fromStdString(table), [&](Batch& b) {
        std::vector<int64_t> rows;
        db_.query("SELECT rowid FROM " + table + " WHERE id=?;",
                  [&](sqlite3_stmt* st) { rows.push_back(sqlite3_column_int64(st, 0)); }, {current_component_id_});
        for (int64_t row : rows) {
            if (new_lmi != loaded_lmi_) b.set(table, row, "LootMatrixIndex", number(new_lmi));
            if (table == "DestructibleComponent" && new_ci != loaded_currency_) b.set(table, row, "CurrencyIndex", number(new_ci));
        }
    });
    if (!saved) return;
    loaded_lmi_ = new_lmi;
    loaded_currency_ = new_ci;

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

} // namespace resource_manager
