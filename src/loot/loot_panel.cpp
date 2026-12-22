#include "loot_panel.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QHeaderView>
#include <QMessageBox>
#include <QInputDialog>
#include <QCheckBox>
#include <sqlite3.h>
#include <sstream>

namespace cdclient_manager {

// ---- helpers ---------------------------------------------------------------

static void set_item(QTableWidget* t, int row, int col, const QString& text,
                     Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(flags);
    t->setItem(row, col, item);
}

static void set_item_ro(QTableWidget* t, int row, int col, const QString& text) {
    set_item(t, row, col, text, Qt::ItemIsSelectable | Qt::ItemIsEnabled);
}

// ---- constructor -----------------------------------------------------------

LootPanel::LootPanel(DbManager& db, QUndoStack* undo_stack, QWidget* parent)
    : QWidget(parent), db_(db), undo_stack_(undo_stack) {

    // ---- Left: matrix list -------------------------------------------------
    filter_edit_ = new QLineEdit;
    filter_edit_->setPlaceholderText("Filter by index or name…");
    connect(filter_edit_, &QLineEdit::textChanged, this, &LootPanel::on_filter_changed);

    matrix_list_ = new QTreeWidget;
    matrix_list_->setHeaderLabels({"LootMatrixIndex", "Used by", "NPC"});
    matrix_list_->setRootIsDecorated(false);
    matrix_list_->setSelectionMode(QAbstractItemView::SingleSelection);
    matrix_list_->setSortingEnabled(true);
    matrix_list_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    matrix_list_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    matrix_list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(matrix_list_, &QTreeWidget::itemSelectionChanged,
            this, &LootPanel::on_matrix_selected);

    auto* add_mat_btn = new QPushButton("+ Matrix");
    auto* rem_mat_btn = new QPushButton("- Matrix");
    connect(add_mat_btn, &QPushButton::clicked, this, &LootPanel::on_add_matrix);
    connect(rem_mat_btn, &QPushButton::clicked, this, &LootPanel::on_remove_matrix);
    auto* mat_btn_row = new QHBoxLayout;
    mat_btn_row->addWidget(add_mat_btn);
    mat_btn_row->addWidget(rem_mat_btn);
    mat_btn_row->addStretch();

    auto* left_widget = new QWidget;
    auto* left_layout = new QVBoxLayout(left_widget);
    left_layout->setContentsMargins(0,0,0,0);
    left_layout->addWidget(filter_edit_);
    left_layout->addWidget(matrix_list_);
    left_layout->addLayout(mat_btn_row);

    // ---- Center: matrix rows -----------------------------------------------
    matrix_label_ = new QLabel("Select a LootMatrix");
    matrix_label_->setStyleSheet("font-weight:bold;");

    matrix_table_ = new QTableWidget(0, 6);
    matrix_table_->setHorizontalHeaderLabels(
        {"LootTableIndex", "RarityTableIndex", "percent", "minDrop", "maxDrop", "flagID"});
    matrix_table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    matrix_table_->horizontalHeader()->setStretchLastSection(true);
    matrix_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(matrix_table_, &QTableWidget::itemSelectionChanged,
            this, &LootPanel::on_matrix_row_selected);
    connect(matrix_table_, &QTableWidget::cellChanged,
            this, &LootPanel::on_matrix_cell_changed);

    auto* add_row_btn = new QPushButton("+ Row");
    auto* rem_row_btn = new QPushButton("- Row");
    connect(add_row_btn, &QPushButton::clicked, this, &LootPanel::on_add_matrix_row);
    connect(rem_row_btn, &QPushButton::clicked, this, &LootPanel::on_remove_matrix_row);
    auto* row_btn_row = new QHBoxLayout;
    row_btn_row->addWidget(add_row_btn);
    row_btn_row->addWidget(rem_row_btn);
    row_btn_row->addStretch();

    auto* center_widget = new QWidget;
    auto* center_layout = new QVBoxLayout(center_widget);
    center_layout->setContentsMargins(4,4,4,4);
    center_layout->addWidget(matrix_label_);
    center_layout->addWidget(matrix_table_);
    center_layout->addLayout(row_btn_row);

    // ---- Right: loot items + rarity ----------------------------------------
    loot_label_ = new QLabel("LootTable items");
    loot_label_->setStyleSheet("font-weight:bold;");

    loot_table_ = new QTableWidget(0, 4);
    loot_table_->setHorizontalHeaderLabels({"LOT", "Name", "sortPriority", "MissionDrop"});
    loot_table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    loot_table_->horizontalHeader()->setStretchLastSection(false);
    loot_table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    loot_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(loot_table_, &QTableWidget::cellChanged,
            this, &LootPanel::on_loot_cell_changed);

    auto* add_item_btn = new QPushButton("+ Item");
    auto* rem_item_btn = new QPushButton("- Item");
    connect(add_item_btn, &QPushButton::clicked, this, &LootPanel::on_add_loot_item);
    connect(rem_item_btn, &QPushButton::clicked, this, &LootPanel::on_remove_loot_item);
    auto* item_btn_row = new QHBoxLayout;
    item_btn_row->addWidget(add_item_btn);
    item_btn_row->addWidget(rem_item_btn);
    item_btn_row->addStretch();

    auto* loot_widget = new QWidget;
    auto* loot_layout = new QVBoxLayout(loot_widget);
    loot_layout->setContentsMargins(4,4,4,4);
    loot_layout->addWidget(loot_label_);
    loot_layout->addWidget(loot_table_);
    loot_layout->addLayout(item_btn_row);

    rarity_label_ = new QLabel("RarityTable");
    rarity_label_->setStyleSheet("font-weight:bold;");

    rarity_table_ = new QTableWidget(0, 3);
    rarity_table_->setHorizontalHeaderLabels({"id", "randmax (cumulative)", "rarity"});
    rarity_table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    rarity_table_->setSelectionBehavior(QAbstractItemView::SelectRows);

    auto* rarity_widget = new QWidget;
    auto* rarity_layout = new QVBoxLayout(rarity_widget);
    rarity_layout->setContentsMargins(4,4,4,4);
    rarity_layout->addWidget(rarity_label_);
    rarity_layout->addWidget(rarity_table_);

    auto* right_splitter = new QSplitter(Qt::Vertical);
    right_splitter->addWidget(loot_widget);
    right_splitter->addWidget(rarity_widget);
    right_splitter->setSizes({300, 150});

    // ---- Main splitter ------------------------------------------------------
    auto* main_splitter = new QSplitter(Qt::Horizontal);
    main_splitter->addWidget(left_widget);
    main_splitter->addWidget(center_widget);
    main_splitter->addWidget(right_splitter);
    main_splitter->setSizes({220, 380, 340});

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->addWidget(main_splitter);
}

// ---- helpers ---------------------------------------------------------------

QString LootPanel::object_name(int lot) {
    if (!db_.is_open()) return {};
    QString result;
    db_.query(
        "SELECT COALESCE(NULLIF(displayName,''),name,'LOT '||CAST(id AS TEXT)) "
        "FROM Objects WHERE id=?;",  // can't bind with our simple helper — use inline
        [&](sqlite3_stmt* s) {
            auto* v = sqlite3_column_text(s, 0);
            if (v) result = QString::fromUtf8(reinterpret_cast<const char*>(v));
        });
    // Fallback: inline query with bound param
    if (result.isEmpty()) {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_.handle(),
            "SELECT COALESCE(NULLIF(displayName,''),NULLIF(name,''),'LOT '||CAST(id AS TEXT)) "
            "FROM Objects WHERE id=?;", -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, lot);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            auto* v = sqlite3_column_text(stmt, 0);
            if (v) result = QString::fromUtf8(reinterpret_cast<const char*>(v));
        }
        sqlite3_finalize(stmt);
    }
    return result.isEmpty() ? QString("LOT %1").arg(lot) : result;
}

// ---- reload ----------------------------------------------------------------

void LootPanel::reload() {
    if (!db_.is_open()) return;
    loading_ = true;
    current_matrix_index_ = -1;
    current_loot_table_index_ = -1;
    current_rarity_table_index_ = -1;
    matrix_table_->setRowCount(0);
    loot_table_->setRowCount(0);
    rarity_table_->setRowCount(0);
    populate_matrix_list();
    loading_ = false;
}

void LootPanel::populate_matrix_list() {
    matrix_list_->clear();

    // For each LootMatrixIndex, find what uses it (vendor/destructible/package)
    // and whether inNpcEditor is set.
    struct MatrixEntry {
        int index;
        bool npc_editor;
        QString used_by;
    };
    std::vector<MatrixEntry> entries;

    db_.query(R"(
        SELECT lmi.LootMatrixIndex, lmi.inNpcEditor,
            GROUP_CONCAT(
                COALESCE(NULLIF(o.displayName,''), o.name, 'LOT '||CAST(o.id AS TEXT))
            , ', ') AS used_by
        FROM LootMatrixIndex lmi
        LEFT JOIN (
            SELECT LootMatrixIndex, id FROM VendorComponent
            UNION ALL
            SELECT LootMatrixIndex, id FROM DestructibleComponent WHERE LootMatrixIndex > 0
            UNION ALL
            SELECT LootMatrixIndex, id FROM PackageComponent
        ) usage ON usage.LootMatrixIndex = lmi.LootMatrixIndex
        LEFT JOIN ComponentsRegistry cr ON cr.component_id = usage.id
        LEFT JOIN Objects o ON o.id = cr.id
        GROUP BY lmi.LootMatrixIndex
        ORDER BY lmi.LootMatrixIndex;
    )", [&](sqlite3_stmt* s) {
        MatrixEntry e;
        e.index      = sqlite3_column_int(s, 0);
        e.npc_editor = sqlite3_column_int(s, 1) != 0;
        auto* ub = sqlite3_column_text(s, 2);
        e.used_by = ub ? QString::fromUtf8(reinterpret_cast<const char*>(ub)) : "";
        entries.push_back(e);
    });

    for (const auto& e : entries) {
        auto* item = new QTreeWidgetItem(matrix_list_);
        item->setText(0, QString::number(e.index));
        item->setText(1, e.used_by);
        item->setText(2, e.npc_editor ? "✓" : "");
        item->setData(0, Qt::UserRole, e.index);
    }

    on_filter_changed(filter_edit_->text());
}

void LootPanel::populate_matrix_rows(int lmi) {
    loading_ = true;
    matrix_table_->setRowCount(0);
    matrix_label_->setText(QString("LootMatrix  %1").arg(lmi));

    db_.query(
        "SELECT LootTableIndex, RarityTableIndex, percent, minToDrop, maxToDrop, flagID "
        "FROM LootMatrix WHERE LootMatrixIndex=? ORDER BY LootTableIndex;",
        // bind via sqlite3 directly
        [](sqlite3_stmt*){});

    // Use bound query
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT LootTableIndex, RarityTableIndex, percent, minToDrop, maxToDrop, "
        "COALESCE(flagID,0) FROM LootMatrix WHERE LootMatrixIndex=? ORDER BY LootTableIndex;",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, lmi);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int row = matrix_table_->rowCount();
        matrix_table_->insertRow(row);
        set_item(matrix_table_, row, 0, QString::number(sqlite3_column_int(stmt, 0)));
        set_item(matrix_table_, row, 1, QString::number(sqlite3_column_int(stmt, 1)));
        set_item(matrix_table_, row, 2, QString::number(sqlite3_column_double(stmt, 2)));
        set_item(matrix_table_, row, 3, QString::number(sqlite3_column_int(stmt, 3)));
        set_item(matrix_table_, row, 4, QString::number(sqlite3_column_int(stmt, 4)));
        set_item(matrix_table_, row, 5, QString::number(sqlite3_column_int(stmt, 5)));
    }
    sqlite3_finalize(stmt);
    loading_ = false;
}

void LootPanel::populate_loot_table(int lti) {
    loading_ = true;
    loot_table_->setRowCount(0);
    loot_label_->setText(QString("LootTable  %1").arg(lti));

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT lt.itemid, lt.sortPriority, lt.MissionDrop "
        "FROM LootTable lt WHERE lt.LootTableIndex=? ORDER BY lt.sortPriority, lt.itemid;",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, lti);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int lot  = sqlite3_column_int(stmt, 0);
        int sp   = sqlite3_column_int(stmt, 1);
        int md   = sqlite3_column_int(stmt, 2);
        int row  = loot_table_->rowCount();
        loot_table_->insertRow(row);
        set_item(loot_table_, row, 0, QString::number(lot));
        set_item_ro(loot_table_, row, 1, object_name(lot));
        set_item(loot_table_, row, 2, QString::number(sp));
        set_item(loot_table_, row, 3, QString::number(md));
    }
    sqlite3_finalize(stmt);
    loading_ = false;
}

void LootPanel::populate_rarity_table(int rti) {
    loading_ = true;
    rarity_table_->setRowCount(0);
    rarity_label_->setText(QString("RarityTable  %1  (rarity 1=common…4=ultra-rare)").arg(rti));

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT id, randmax, rarity FROM RarityTable "
        "WHERE RarityTableIndex=? ORDER BY randmax;",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, rti);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int row = rarity_table_->rowCount();
        rarity_table_->insertRow(row);
        set_item_ro(rarity_table_, row, 0, QString::number(sqlite3_column_int(stmt, 0)));
        set_item(rarity_table_, row, 1, QString::number(sqlite3_column_double(stmt, 1)));
        set_item_ro(rarity_table_, row, 2, QString::number(sqlite3_column_int(stmt, 2)));
    }
    sqlite3_finalize(stmt);
    loading_ = false;
}

// ---- slots -----------------------------------------------------------------

void LootPanel::on_matrix_selected() {
    auto items = matrix_list_->selectedItems();
    if (items.isEmpty()) return;
    int lmi = items.first()->data(0, Qt::UserRole).toInt();
    current_matrix_index_ = lmi;
    current_loot_table_index_ = -1;
    current_rarity_table_index_ = -1;
    populate_matrix_rows(lmi);
    loot_table_->setRowCount(0);
    rarity_table_->setRowCount(0);
    loot_label_->setText("LootTable items");
    rarity_label_->setText("RarityTable");
}

void LootPanel::on_matrix_row_selected() {
    auto rows = matrix_table_->selectedItems();
    if (rows.isEmpty()) return;
    int row = matrix_table_->currentRow();
    auto* lti_item = matrix_table_->item(row, 0);
    auto* rti_item = matrix_table_->item(row, 1);
    if (!lti_item || !rti_item) return;
    int lti = lti_item->text().toInt();
    int rti = rti_item->text().toInt();
    if (lti != current_loot_table_index_) {
        current_loot_table_index_ = lti;
        populate_loot_table(lti);
    }
    if (rti != current_rarity_table_index_) {
        current_rarity_table_index_ = rti;
        populate_rarity_table(rti);
    }
}

void LootPanel::on_matrix_cell_changed(int row, int col) {
    if (loading_ || current_matrix_index_ < 0) return;
    auto* lti_item = matrix_table_->item(row, 0);
    if (!lti_item) return;
    int lti = lti_item->text().toInt();

    static const char* cols[] = {"LootTableIndex","RarityTableIndex","percent",
                                  "minToDrop","maxToDrop","flagID"};
    auto* item = matrix_table_->item(row, col);
    if (!item) return;
    QString val = item->text();

    // We need to identify the row uniquely — use LootTableIndex + LootMatrixIndex
    // (there can be only one LTI per LMI per the schema's intent, but use id for safety)
    // Actually there's no id in LootMatrix in older versions, use LTI+LMI as key
    std::string sql = std::string("UPDATE LootMatrix SET ") + cols[col]
        + " = ? WHERE LootMatrixIndex = ? AND LootTableIndex = ?;";
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &stmt, nullptr);
    if (col == 2) sqlite3_bind_double(stmt, 1, val.toDouble());
    else          sqlite3_bind_int(stmt, 1, val.toInt());
    sqlite3_bind_int(stmt, 2, current_matrix_index_);
    sqlite3_bind_int(stmt, 3, lti);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    emit status_message(QString("Updated LootMatrix %1 row LTI=%2 %3=%4")
        .arg(current_matrix_index_).arg(lti).arg(cols[col]).arg(val));

    // If LTI or RTI changed, reload detail panels
    if (col == 0 || col == 1) {
        loading_ = true;
        current_loot_table_index_ = -1;
        current_rarity_table_index_ = -1;
        loading_ = false;
    }
}

void LootPanel::on_loot_cell_changed(int row, int col) {
    if (loading_ || current_loot_table_index_ < 0) return;
    auto* lot_item = loot_table_->item(row, 0);
    if (!lot_item) return;
    int lot = lot_item->text().toInt();
    auto* item = loot_table_->item(row, col);
    if (!item) return;

    static const char* cols[] = {"itemid","","sortPriority","MissionDrop"};
    if (col == 1) return; // name column is read-only
    std::string sql = std::string("UPDATE LootTable SET ") + cols[col]
        + " = ? WHERE LootTableIndex = ? AND itemid = ?;";
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(), sql.c_str(), -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, item->text().toInt());
    sqlite3_bind_int(stmt, 2, current_loot_table_index_);
    sqlite3_bind_int(stmt, 3, lot);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    emit status_message(QString("Updated LootTable %1 item LOT=%2")
        .arg(current_loot_table_index_).arg(lot));

    // If LOT changed, refresh name
    if (col == 0) {
        loading_ = true;
        int new_lot = item->text().toInt();
        auto* name_item = loot_table_->item(row, 1);
        if (name_item) name_item->setText(object_name(new_lot));
        loading_ = false;
    }
}

void LootPanel::on_add_matrix() {
    if (!db_.is_open()) return;
    // Find next free LootMatrixIndex
    int next_id = 1;
    db_.query("SELECT MAX(LootMatrixIndex)+1 FROM LootMatrixIndex;",
              [&](sqlite3_stmt* s) { next_id = sqlite3_column_int(s, 0); });
    bool ok;
    int idx = QInputDialog::getInt(this, "New LootMatrix",
        "LootMatrixIndex:", next_id, 1, 99999, 1, &ok);
    if (!ok) return;
    try {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_.handle(),
            "INSERT INTO LootMatrixIndex (LootMatrixIndex, inNpcEditor) VALUES (?,0);",
            -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, idx);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        populate_matrix_list();
        emit status_message(QString("Created LootMatrixIndex %1").arg(idx));
    } catch (const DbError& e) {
        QMessageBox::warning(this, "Error", e.what());
    }
}

void LootPanel::on_remove_matrix() {
    if (current_matrix_index_ < 0) return;
    auto ans = QMessageBox::question(this, "Remove LootMatrix",
        QString("Delete LootMatrixIndex %1 and all its rows?")
            .arg(current_matrix_index_));
    if (ans != QMessageBox::Yes) return;
    try {
        sqlite3_stmt* stmt = nullptr;
        sqlite3_prepare_v2(db_.handle(),
            "DELETE FROM LootMatrix WHERE LootMatrixIndex=?;", -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, current_matrix_index_);
        sqlite3_step(stmt); sqlite3_finalize(stmt);
        sqlite3_prepare_v2(db_.handle(),
            "DELETE FROM LootMatrixIndex WHERE LootMatrixIndex=?;", -1, &stmt, nullptr);
        sqlite3_bind_int(stmt, 1, current_matrix_index_);
        sqlite3_step(stmt); sqlite3_finalize(stmt);
        current_matrix_index_ = -1;
        matrix_table_->setRowCount(0);
        loot_table_->setRowCount(0);
        rarity_table_->setRowCount(0);
        populate_matrix_list();
        emit status_message("LootMatrix deleted");
    } catch (const DbError& e) {
        QMessageBox::warning(this, "Error", e.what());
    }
}

void LootPanel::on_add_matrix_row() {
    if (current_matrix_index_ < 0 || !db_.is_open()) return;
    bool ok;
    int lti = QInputDialog::getInt(this, "Add LootMatrix Row",
        "LootTableIndex:", 1, 1, 99999, 1, &ok);
    if (!ok) return;
    int rti = QInputDialog::getInt(this, "Add LootMatrix Row",
        "RarityTableIndex:", 1, 1, 99999, 1, &ok);
    if (!ok) return;

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "INSERT INTO LootMatrix (LootMatrixIndex,LootTableIndex,RarityTableIndex,"
        "percent,minToDrop,maxToDrop,id,flagID) VALUES (?,?,?,1.0,1,1,0,0);",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, current_matrix_index_);
    sqlite3_bind_int(stmt, 2, lti);
    sqlite3_bind_int(stmt, 3, rti);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    populate_matrix_rows(current_matrix_index_);
    emit status_message(QString("Added LootMatrix row LTI=%1 RTI=%2").arg(lti).arg(rti));
}

void LootPanel::on_remove_matrix_row() {
    int row = matrix_table_->currentRow();
    if (row < 0 || current_matrix_index_ < 0) return;
    auto* lti_item = matrix_table_->item(row, 0);
    if (!lti_item) return;
    int lti = lti_item->text().toInt();
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "DELETE FROM LootMatrix WHERE LootMatrixIndex=? AND LootTableIndex=?;",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, current_matrix_index_);
    sqlite3_bind_int(stmt, 2, lti);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    populate_matrix_rows(current_matrix_index_);
    emit status_message(QString("Removed LootMatrix row LTI=%1").arg(lti));
}

void LootPanel::on_add_loot_item() {
    if (current_loot_table_index_ < 0 || !db_.is_open()) return;
    bool ok;
    int lot = QInputDialog::getInt(this, "Add Item to LootTable",
        "Item LOT:", 0, 0, 999999, 1, &ok);
    if (!ok) return;
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "INSERT INTO LootTable (itemid,LootTableIndex,id,MissionDrop,sortPriority) "
        "VALUES (?,?,0,0,0);",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, lot);
    sqlite3_bind_int(stmt, 2, current_loot_table_index_);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    populate_loot_table(current_loot_table_index_);
    emit status_message(QString("Added LOT %1 to LootTable %2").arg(lot).arg(current_loot_table_index_));
}

void LootPanel::on_remove_loot_item() {
    int row = loot_table_->currentRow();
    if (row < 0 || current_loot_table_index_ < 0) return;
    auto* lot_item = loot_table_->item(row, 0);
    if (!lot_item) return;
    int lot = lot_item->text().toInt();
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "DELETE FROM LootTable WHERE LootTableIndex=? AND itemid=?;",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, current_loot_table_index_);
    sqlite3_bind_int(stmt, 2, lot);
    sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    populate_loot_table(current_loot_table_index_);
    emit status_message(QString("Removed LOT %1 from LootTable %2").arg(lot).arg(current_loot_table_index_));
}

void LootPanel::on_filter_changed(const QString& text) {
    for (int i = 0; i < matrix_list_->topLevelItemCount(); ++i) {
        auto* item = matrix_list_->topLevelItem(i);
        bool match = text.isEmpty()
            || item->text(0).contains(text, Qt::CaseInsensitive)
            || item->text(1).contains(text, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

} // namespace cdclient_manager
