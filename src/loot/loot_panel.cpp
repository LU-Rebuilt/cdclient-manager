#include "loot_panel.h"
#include "core/goods.h"
#include "panels/picker.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QHeaderView>
#include <QMessageBox>
#include <QInputDialog>
#include <QCheckBox>
#include <QSignalBlocker>
#include <QTimer>
#include <sqlite3.h>
#include <sstream>

namespace resource_manager {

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

// The rowid of the database row that a table row shows; kept on its first cell. The tables have
// no key of their own.
static void set_rowid(QTableWidget* t, int row, qlonglong rowid) { t->item(row, 0)->setData(Qt::UserRole, rowid); }
static QVariant rowid_of(QTableWidget* t, int row) {
    const auto* item = row >= 0 ? t->item(row, 0) : nullptr;
    return item ? item->data(Qt::UserRole) : QVariant();
}

// ---- constructor -----------------------------------------------------------

LootPanel::LootPanel(Editor& editor, Names& names, QWidget* parent)
    : QWidget(parent), db_(editor.db()), editor_(editor), names_(names) {

    // ---- Left: matrix list -------------------------------------------------
    filter_edit_ = new QLineEdit;
    filter_edit_->setPlaceholderText("Filter by index or name…");
    connect(filter_edit_, &QLineEdit::textChanged, this, &LootPanel::on_filter_changed);

    matrix_list_ = new QTreeWidget;
    matrix_list_->setHeaderLabels({"LootMatrixIndex", "Used by", "NPC"});
    matrix_list_->setRootIsDecorated(false);
    matrix_list_->setSelectionMode(QAbstractItemView::SingleSelection);
    matrix_list_->setSortingEnabled(true);
    matrix_list_->sortByColumn(0, Qt::AscendingOrder);
    matrix_list_->header()->setStretchLastSection(false);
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
    connect(rarity_table_, &QTableWidget::cellChanged,
            this, &LootPanel::on_rarity_cell_changed);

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
    main_splitter->setSizes({330, 330, 340});

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->addWidget(main_splitter);

    // An undo, or an edit in another tab. Later, because a table may still be finishing its edit.
    auto* refresh = new QTimer(this);
    refresh->setSingleShot(true);
    connect(refresh, &QTimer::timeout, this, [this] {
        const int matrix = current_matrix_index_, loot = current_loot_table_index_, rarity = current_rarity_table_index_;
        loading_ = true;
        populate_matrix_list();
        for (int i = 0; i < matrix_list_->topLevelItemCount(); ++i)
            if (matrix_list_->topLevelItem(i)->data(0, Qt::UserRole).toInt() == matrix)
                matrix_list_->setCurrentItem(matrix_list_->topLevelItem(i));
        if (matrix >= 0) populate_matrix_rows(matrix);
        if (loot >= 0) populate_loot_table(loot);
        if (rarity >= 0) populate_rarity_table(rarity);
        current_matrix_index_ = matrix;
        current_loot_table_index_ = loot;
        current_rarity_table_index_ = rarity;
        loading_ = false;
    });
    connect(&editor_, &Editor::changed, this, [refresh](const std::vector<Change>& changes) {
        for (const Change& c : changes)
            if (c.table.starts_with("Loot") || c.table == "RarityTable") return refresh->start();
    });
}

// ---- helpers ---------------------------------------------------------------

QString LootPanel::object_name(int lot) {
    if (!db_.is_open()) return {};
    QString result;
    db_.query("SELECT COALESCE(NULLIF(displayName,''),NULLIF(name,'')) FROM Objects WHERE id=?;",
        [&](sqlite3_stmt* s) {
            const QString v = db_.text(s, 0);
            result = v;
        }, {lot});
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

    // For each LootMatrixIndex, find what uses it and whether inNpcEditor is set.
    struct MatrixEntry {
        int index;
        bool npc_editor;
        QString used_by;
    };
    std::vector<MatrixEntry> entries;

    // The same component id means different components for different component types.
    db_.query(R"(
        WITH component(LootMatrixIndex, id, type, kind) AS (
            SELECT LootMatrixIndex, id, 16, 'Vendor' FROM VendorComponent
            UNION ALL
            SELECT LootMatrixIndex, id, 7, 'Destructible' FROM DestructibleComponent
            UNION ALL
            SELECT LootMatrixIndex, id, 53, 'Package' FROM PackageComponent
        ), usage(LootMatrixIndex, name) AS (
            SELECT c.LootMatrixIndex,
                   COALESCE(NULLIF(o.displayName,''), NULLIF(o.name,''), 'LOT '||cr.id,
                            c.kind||'Component '||c.id||' (no object)')
            FROM component c
            LEFT JOIN ComponentsRegistry cr ON cr.component_id = c.id AND cr.component_type = c.type
            LEFT JOIN Objects o ON o.id = cr.id
            UNION ALL
            SELECT LootMatrixIndex, 'SmashableComponent '||id FROM SmashableComponent
            UNION ALL
            SELECT LootMatrixIndex, 'Activity '||objectTemplate||COALESCE(' ('||NULLIF(description,'')||')','')
            FROM ActivityRewards
            UNION ALL
            SELECT lootMatrixID, 'Smash chain '||chainIndex||' level '||chainLevel FROM SmashableChain
        )
        SELECT lmi.LootMatrixIndex, lmi.inNpcEditor, GROUP_CONCAT(u.name, ', ')
        FROM LootMatrixIndex lmi
        LEFT JOIN (SELECT DISTINCT LootMatrixIndex, name FROM usage) u ON u.LootMatrixIndex = lmi.LootMatrixIndex
        GROUP BY lmi.LootMatrixIndex
        ORDER BY lmi.LootMatrixIndex;
    )", [&](sqlite3_stmt* s) {
        MatrixEntry e;
        e.index      = sqlite3_column_int(s, 0);
        e.npc_editor = sqlite3_column_int(s, 1) != 0;
        const QString ub = db_.text(s, 2);
        e.used_by = ub;
        entries.push_back(e);
    });

    for (const auto& e : entries) {
        auto* item = new QTreeWidgetItem(matrix_list_);
        item->setData(0, Qt::DisplayRole, e.index);  // a number, so that it sorts as one
        item->setText(1, e.used_by);
        item->setText(2, e.npc_editor ? "✓" : "");
        item->setData(0, Qt::UserRole, e.index);
    }

    on_filter_changed(filter_edit_->text());
}

void LootPanel::populate_matrix_rows(int lmi) {
    loading_ = true;
    const QVariant current = rowid_of(matrix_table_, matrix_table_->currentRow());
    const int column = matrix_table_->currentColumn();
    matrix_table_->setRowCount(0);
    matrix_label_->setText(QString("LootMatrix  %1").arg(lmi));

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT LootTableIndex, RarityTableIndex, percent, minToDrop, maxToDrop, "
        "COALESCE(flagID,0), rowid FROM LootMatrix WHERE LootMatrixIndex=? ORDER BY LootTableIndex;",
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
        set_rowid(matrix_table_, row, sqlite3_column_int64(stmt, 6));
    }
    sqlite3_finalize(stmt);
    // The same row, which may have moved
    for (int row = 0; current.isValid() && row < matrix_table_->rowCount(); ++row) {
        if (rowid_of(matrix_table_, row) != current) continue;
        const QSignalBlocker block(matrix_table_);
        matrix_table_->setCurrentCell(row, column);
    }
    loading_ = false;
}

void LootPanel::populate_loot_table(int lti) {
    loading_ = true;
    loot_table_->setRowCount(0);
    loot_label_->setText(QString("LootTable  %1").arg(lti));

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT lt.itemid, lt.sortPriority, lt.MissionDrop, lt.rowid "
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
        set_rowid(loot_table_, row, sqlite3_column_int64(stmt, 3));
    }
    sqlite3_finalize(stmt);
    loading_ = false;
}

void LootPanel::populate_rarity_table(int rti) {
    loading_ = true;
    rarity_table_->setRowCount(0);
    rarity_label_->setText(QString("RarityTable  %1  (rarity 1 is the most common)").arg(rti));

    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db_.handle(),
        "SELECT id, randmax, rarity, rowid FROM RarityTable "
        "WHERE RarityTableIndex=? ORDER BY randmax;",
        -1, &stmt, nullptr);
    sqlite3_bind_int(stmt, 1, rti);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int row = rarity_table_->rowCount();
        rarity_table_->insertRow(row);
        set_item_ro(rarity_table_, row, 0, QString::number(sqlite3_column_int(stmt, 0)));
        set_item(rarity_table_, row, 1, QString::number(sqlite3_column_double(stmt, 1)));
        set_rowid(rarity_table_, row, sqlite3_column_int64(stmt, 3));
        set_item_ro(rarity_table_, row, 2, QString::number(sqlite3_column_int(stmt, 2)));
    }
    sqlite3_finalize(stmt);
    loading_ = false;
}

// ---- slots -----------------------------------------------------------------

void LootPanel::on_matrix_selected() {
    if (loading_) return;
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
    if (loading_) return;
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

// The number typed in a cell, or nothing if it is not one.
static QVariant typed_number(const QTableWidgetItem* item, bool real) {
    bool ok = false;
    const QString text = item->text().trimmed();
    const QVariant value = real ? QVariant(text.toDouble(&ok)) : QVariant(text.toInt(&ok));
    return ok ? value : QVariant();
}

void LootPanel::on_matrix_cell_changed(int row, int col) {
    if (loading_ || current_matrix_index_ < 0) return;
    static const char* cols[] = {"LootTableIndex","RarityTableIndex","percent",
                                  "minToDrop","maxToDrop","flagID"};
    const QVariant value = typed_number(matrix_table_->item(row, col), col == 2);
    const bool saved = value.isValid() &&
        editor_.set("LootMatrix", rowid_of(matrix_table_, row).toLongLong(), cols[col], value);
    if (!saved) {
        // Show what is stored. Later, because the table is still finishing the edit.
        QTimer::singleShot(0, this, [this] { populate_matrix_rows(current_matrix_index_); });
        return;
    }
    emit status_message(QString("LootMatrix %1: %2 = %3")
        .arg(current_matrix_index_).arg(cols[col], value.toString()));

    // Other tables to show
    if (col == 0 || col == 1) QTimer::singleShot(0, this, &LootPanel::on_matrix_row_selected);
}

void LootPanel::on_loot_cell_changed(int row, int col) {
    if (loading_ || current_loot_table_index_ < 0 || col == 1) return;  // 1: the name
    static const char* cols[] = {"itemid","","sortPriority","MissionDrop"};
    const QVariant value = typed_number(loot_table_->item(row, col), false);
    const bool saved = value.isValid() &&
        editor_.set("LootTable", rowid_of(loot_table_, row).toLongLong(), cols[col], value);
    if (!saved) {
        QTimer::singleShot(0, this, [this] { populate_loot_table(current_loot_table_index_); });
        return;
    }
    emit status_message(QString("LootTable %1: %2 = %3")
        .arg(current_loot_table_index_).arg(cols[col], value.toString()));

    if (col == 0) {
        loading_ = true;
        if (auto* name_item = loot_table_->item(row, 1)) name_item->setText(object_name(value.toInt()));
        loading_ = false;
    }
}

void LootPanel::on_rarity_cell_changed(int row, int col) {
    if (loading_ || current_rarity_table_index_ < 0 || col != 1) return;
    const QVariant value = typed_number(rarity_table_->item(row, col), true);
    if (value.isValid() && editor_.set("RarityTable", rowid_of(rarity_table_, row).toLongLong(), "randmax", value)) {
        emit status_message(QString("RarityTable %1: randmax = %2").arg(current_rarity_table_index_).arg(value.toString()));
        return;
    }
    QTimer::singleShot(0, this, [this] { populate_rarity_table(current_rarity_table_index_); });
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
    bool exists = false;
    db_.query("SELECT 1 FROM LootMatrixIndex WHERE LootMatrixIndex=?;", [&](sqlite3_stmt*) { exists = true; }, {idx});
    if (exists) {
        QMessageBox::warning(this, "Not Saved", QString("LootMatrixIndex %1 already exists.").arg(idx));
        return;
    }
    if (!editor_.insert("LootMatrixIndex", {{"LootMatrixIndex", idx}, {"inNpcEditor", 0}})) return;
    populate_matrix_list();
    for (int i = 0; i < matrix_list_->topLevelItemCount(); ++i)
        if (matrix_list_->topLevelItem(i)->data(0, Qt::UserRole).toInt() == idx) matrix_list_->setCurrentItem(matrix_list_->topLevelItem(i));
    emit status_message(QString("Created LootMatrixIndex %1").arg(idx));
}

void LootPanel::on_remove_matrix() {
    if (current_matrix_index_ < 0) return;
    auto ans = QMessageBox::question(this, "Remove LootMatrix",
        QString("Delete LootMatrixIndex %1 and all its rows?")
            .arg(current_matrix_index_));
    if (ans != QMessageBox::Yes) return;
    const bool deleted = editor_.run(QString("Delete LootMatrix %1").arg(current_matrix_index_), [&](Batch& b) {
        for (const char* table : {"LootMatrix", "LootMatrixIndex"}) {
            std::vector<int64_t> rows;
            db_.query(std::string("SELECT rowid FROM ") + table + " WHERE LootMatrixIndex=?;",
                      [&](sqlite3_stmt* st) { rows.push_back(sqlite3_column_int64(st, 0)); }, {current_matrix_index_});
            for (int64_t row : rows) b.remove(table, row);
        }
    });
    if (!deleted) return;
    current_matrix_index_ = -1;
    matrix_table_->setRowCount(0);
    loot_table_->setRowCount(0);
    rarity_table_->setRowCount(0);
    populate_matrix_list();
    emit status_message("LootMatrix deleted");
}

void LootPanel::on_add_matrix_row() {
    if (current_matrix_index_ < 0 || !db_.is_open()) return;
    bool ok;
    const int fresh = static_cast<int>(free_number(db_, "LootTableIndex", "LootTableIndex"));
    int lti = QInputDialog::getInt(this, "Add LootMatrix Row",
        QString("LootTableIndex (%1 is a new, empty table):").arg(fresh), fresh, 1, 99999, 1, &ok);
    if (!ok) return;
    int rti = QInputDialog::getInt(this, "Add LootMatrix Row",
        "RarityTableIndex:", 1, 1, 99999, 1, &ok);
    if (!ok) return;

    const bool there = db_.first("SELECT 1 FROM LootTableIndex WHERE LootTableIndex=?;", {lti}).isValid();
    if (!editor_.run("Add to LootMatrix", [&](Batch& b) {
            if (!there) b.insert("LootTableIndex", {{"LootTableIndex", lti}});
            b.insert("LootMatrix", {{"LootMatrixIndex", current_matrix_index_}, {"LootTableIndex", lti}, {"RarityTableIndex", rti}, {"percent", 1.0}, {"minToDrop", 1},
                                    {"maxToDrop", 1}, {"id", free_number(db_, "LootMatrix", "id")}});
        })) return;
    populate_matrix_rows(current_matrix_index_);
    emit status_message(QString("Added LootMatrix row LTI=%1 RTI=%2").arg(lti).arg(rti));
}

void LootPanel::on_remove_matrix_row() {
    int row = matrix_table_->currentRow();
    if (row < 0 || current_matrix_index_ < 0) return;
    auto* lti_item = matrix_table_->item(row, 0);
    if (!lti_item) return;
    int lti = lti_item->text().toInt();
    if (!editor_.remove("LootMatrix", {rowid_of(matrix_table_, row).toLongLong()})) return;
    populate_matrix_rows(current_matrix_index_);
    emit status_message(QString("Removed LootMatrix row LTI=%1").arg(lti));
}

void LootPanel::on_add_loot_item() {
    if (current_loot_table_index_ < 0 || !db_.is_open()) return;
    const auto chosen = pick(this, names_, "Objects", "id");
    if (!chosen) return;
    const int lot = static_cast<int>(*chosen);
    if (!editor_.insert("LootTable", {{"itemid", lot}, {"LootTableIndex", current_loot_table_index_},
                                      {"id", free_number(db_, "LootTable", "id")}, {"MissionDrop", 0}, {"sortPriority", 0}})) return;
    populate_loot_table(current_loot_table_index_);
    emit status_message(QString("Added LOT %1 to LootTable %2").arg(lot).arg(current_loot_table_index_));
}

void LootPanel::on_remove_loot_item() {
    int row = loot_table_->currentRow();
    if (row < 0 || current_loot_table_index_ < 0) return;
    auto* lot_item = loot_table_->item(row, 0);
    if (!lot_item) return;
    int lot = lot_item->text().toInt();
    if (!editor_.remove("LootTable", {rowid_of(loot_table_, row).toLongLong()})) return;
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

} // namespace resource_manager
