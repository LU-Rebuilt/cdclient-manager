#include "vendor_panel.h"

#include <QMessageBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QPushButton>
#include <QHeaderView>
#include <QSplitter>
#include <sqlite3.h>

namespace cdclient_manager {

VendorPanel::VendorPanel(DbManager& db, QUndoStack* undo_stack, QWidget* parent)
    : QWidget(parent), db_(db), undo_stack_(undo_stack) {

    // ---- Left: vendor list -------------------------------------------------
    filter_edit_ = new QLineEdit;
    filter_edit_->setPlaceholderText("Filter vendors…");
    connect(filter_edit_, &QLineEdit::textChanged, this, &VendorPanel::on_filter_changed);

    vendor_list_ = new QTreeWidget;
    vendor_list_->setHeaderLabels({"Name", "LMI", "Buy×", "Sell×"});
    vendor_list_->setRootIsDecorated(false);
    vendor_list_->setSortingEnabled(true);
    vendor_list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    vendor_list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    vendor_list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    vendor_list_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    connect(vendor_list_, &QTreeWidget::itemSelectionChanged,
            this, &VendorPanel::on_vendor_selected);

    auto* left_widget = new QWidget;
    auto* left_layout = new QVBoxLayout(left_widget);
    left_layout->setContentsMargins(0,0,0,0);
    left_layout->addWidget(filter_edit_);
    left_layout->addWidget(vendor_list_);

    // ---- Right: detail + stock ---------------------------------------------
    detail_label_ = new QLabel("Select a vendor");
    detail_label_->setStyleSheet("font-weight:bold; font-size:12px;");

    lmi_spin_ = new QSpinBox;
    lmi_spin_->setRange(0, 99999);
    lmi_spin_->setToolTip("LootMatrixIndex — determines which items this vendor sells");

    buy_spin_ = new QDoubleSpinBox;
    buy_spin_->setRange(0.0, 100.0);
    buy_spin_->setDecimals(4);
    buy_spin_->setSingleStep(0.05);
    buy_spin_->setToolTip("buyScalar — multiplier on item base value for buy price");

    sell_spin_ = new QDoubleSpinBox;
    sell_spin_->setRange(0.0, 1.0);
    sell_spin_->setDecimals(4);
    sell_spin_->setSingleStep(0.01);
    sell_spin_->setToolTip("sellScalar — multiplier on base value when player sells to vendor");

    refresh_spin_ = new QDoubleSpinBox;
    refresh_spin_->setRange(0.0, 99999.0);
    refresh_spin_->setDecimals(1);
    refresh_spin_->setToolTip("refreshTimeSeconds — how often vendor stock refreshes (0 = never)");

    open_lmi_btn_ = new QPushButton("Open in Loot Editor →");
    connect(open_lmi_btn_, &QPushButton::clicked, this, [this] {
        if (current_vendor_id_ >= 0)
            emit navigate_to_loot_matrix(lmi_spin_->value());
    });

    auto* save_btn = new QPushButton("Save");
    save_btn->setDefault(true);
    connect(save_btn, &QPushButton::clicked, this, &VendorPanel::on_save_vendor);

    auto* form = new QFormLayout;
    form->addRow("LootMatrixIndex:", lmi_spin_);
    form->addRow("buyScalar:", buy_spin_);
    form->addRow("sellScalar:", sell_spin_);
    form->addRow("refreshTime (s):", refresh_spin_);

    auto* btn_row = new QHBoxLayout;
    btn_row->addWidget(open_lmi_btn_);
    btn_row->addStretch();
    btn_row->addWidget(save_btn);

    auto* detail_box = new QGroupBox("Vendor Properties");
    auto* detail_layout = new QVBoxLayout(detail_box);
    detail_layout->addWidget(detail_label_);
    detail_layout->addLayout(form);
    detail_layout->addLayout(btn_row);

    // Stock table (items from LootMatrix → LootTable)
    stock_table_ = new QTableWidget(0, 4);
    stock_table_->setHorizontalHeaderLabels({"LOT", "Name", "Rarity", "Base Value"});
    stock_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    stock_table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    stock_table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    stock_table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    stock_table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);

    auto* stock_box = new QGroupBox("Stock (items in LootMatrix)");
    auto* stock_layout = new QVBoxLayout(stock_box);
    stock_layout->addWidget(stock_table_);

    auto* right_splitter = new QSplitter(Qt::Vertical);
    right_splitter->addWidget(detail_box);
    right_splitter->addWidget(stock_box);
    right_splitter->setSizes({160, 400});

    auto* main_splitter = new QSplitter(Qt::Horizontal);
    main_splitter->addWidget(left_widget);
    main_splitter->addWidget(right_splitter);
    main_splitter->setSizes({280, 660});

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->addWidget(main_splitter);
}

void VendorPanel::reload() {
    if (!db_.is_open()) return;
    loading_ = true;
    current_vendor_id_ = -1;
    stock_table_->setRowCount(0);
    populate_vendor_list();
    loading_ = false;
}

void VendorPanel::populate_vendor_list() {
    vendor_list_->clear();

    db_.query(R"(
        SELECT v.id, v.LootMatrixIndex, v.buyScalar, v.sellScalar,
               COALESCE(NULLIF(o.displayName,''), o.name, 'id='||CAST(v.id AS TEXT)) AS nm
        FROM VendorComponent v
        LEFT JOIN ComponentsRegistry cr ON cr.component_id=v.id AND cr.component_type=16
        LEFT JOIN Objects o ON o.id=cr.id
        ORDER BY nm;
    )", [&](sqlite3_stmt* s) {
        int  id  = sqlite3_column_int(s, 0);
        int  lmi = sqlite3_column_int(s, 1);
        double buy = sqlite3_column_double(s, 2);
        double sel = sqlite3_column_double(s, 3);
        auto* nm_v = sqlite3_column_text(s, 4);
        QString nm = nm_v ? QString::fromUtf8(reinterpret_cast<const char*>(nm_v)) : "";

        auto* item = new QTreeWidgetItem(vendor_list_);
        item->setText(0, nm);
        item->setText(1, QString::number(lmi));
        item->setText(2, QString::number(buy, 'f', 2));
        item->setText(3, QString::number(sel, 'f', 2));
        item->setData(0, Qt::UserRole, id);
    });

    on_filter_changed(filter_edit_->text());
}

void VendorPanel::populate_vendor_stock(int lmi) {
    stock_table_->setRowCount(0);
    if (lmi <= 0) return;

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(), R"(
        SELECT DISTINCT lt.itemid,
            COALESCE(NULLIF(o.displayName,''), o.name, 'LOT '||CAST(lt.itemid AS TEXT)),
            COALESCE(ic.rarity, 0),
            COALESCE(ic.baseValue, 0)
        FROM LootMatrix lm
        JOIN LootTable lt ON lt.LootTableIndex = lm.LootTableIndex
        LEFT JOIN Objects o ON o.id = lt.itemid
        LEFT JOIN ComponentsRegistry cr ON cr.id = lt.itemid AND cr.component_type=11
        LEFT JOIN ItemComponent ic ON ic.id = cr.component_id
        WHERE lm.LootMatrixIndex = ?
        ORDER BY lt.sortPriority, lt.itemid;
    )", -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, lmi);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int row = stock_table_->rowCount();
        stock_table_->insertRow(row);
        stock_table_->setItem(row, 0, new QTableWidgetItem(
            QString::number(sqlite3_column_int(stmt, 0))));
        auto* nm = sqlite3_column_text(stmt, 1);
        stock_table_->setItem(row, 1, new QTableWidgetItem(
            nm ? QString::fromUtf8(reinterpret_cast<const char*>(nm)) : ""));
        stock_table_->setItem(row, 2, new QTableWidgetItem(
            QString::number(sqlite3_column_int(stmt, 2))));
        stock_table_->setItem(row, 3, new QTableWidgetItem(
            QString::number(sqlite3_column_int(stmt, 3))));
    }
    sqlite3_finalize(stmt);
}

void VendorPanel::on_vendor_selected() {
    auto items = vendor_list_->selectedItems();
    if (items.isEmpty()) return;
    int vendor_id = items.first()->data(0, Qt::UserRole).toInt();
    current_vendor_id_ = vendor_id;

    // Load vendor props
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT LootMatrixIndex, buyScalar, sellScalar, refreshTimeSeconds "
        "FROM VendorComponent WHERE id=?;", -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, vendor_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        loading_ = true;
        int lmi = sqlite3_column_int(stmt, 0);
        lmi_spin_->setValue(lmi);
        buy_spin_->setValue(sqlite3_column_double(stmt, 1));
        sell_spin_->setValue(sqlite3_column_double(stmt, 2));
        refresh_spin_->setValue(sqlite3_column_double(stmt, 3));
        remember_shown();
        loading_ = false;

        detail_label_->setText(items.first()->text(0));
        populate_vendor_stock(lmi);
    }
    sqlite3_finalize(stmt);
}

void VendorPanel::remember_shown() {
    shown_ = {lmi_spin_->value(), buy_spin_->value(), sell_spin_->value(), refresh_spin_->value()};
}

void VendorPanel::on_save_vendor() {
    if (current_vendor_id_ < 0 || !db_.is_open()) return;
    // Only what was changed, so a number the boxes show rounded stays as it is.
    std::string set;
    std::vector<QVariant> values;
    auto add = [&](const char* column, const QVariant& value, const QVariant& shown) {
        if (value == shown) return;
        set += (set.empty() ? "" : ", ") + std::string(column) + "=?";
        values.push_back(value);
    };
    add("LootMatrixIndex", lmi_spin_->value(), shown_[0]);
    add("buyScalar", buy_spin_->value(), shown_[1]);
    add("sellScalar", sell_spin_->value(), shown_[2]);
    add("refreshTimeSeconds", refresh_spin_->value(), shown_[3]);
    if (values.empty()) return;
    values.push_back(current_vendor_id_);
    try {
        db_.run("UPDATE VendorComponent SET " + set + " WHERE id=?;", values);
    } catch (const DbError& e) {
        QMessageBox::warning(this, "Not Saved", QString::fromUtf8(e.what()));
        return;
    }
    remember_shown();

    populate_vendor_stock(lmi_spin_->value());
    populate_vendor_list(); // refresh scalar columns in list
    emit status_message(QString("Saved vendor id=%1").arg(current_vendor_id_));
}

void VendorPanel::on_filter_changed(const QString& text) {
    for (int i = 0; i < vendor_list_->topLevelItemCount(); ++i) {
        auto* item = vendor_list_->topLevelItem(i);
        bool match = text.isEmpty()
            || item->text(0).contains(text, Qt::CaseInsensitive)
            || item->text(1).contains(text, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

} // namespace cdclient_manager
