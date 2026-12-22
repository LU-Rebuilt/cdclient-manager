#include "table_view_panel.h"

#include <QAction>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>

namespace cdclient_manager {

TableViewPanel::TableViewPanel(DbManager& db, QUndoStack* undo_stack, QWidget* parent)
    : QWidget(parent), db_(db), undo_stack_(undo_stack) {

    model_ = new TableModel(db_, undo_stack_, this);
    connect(model_, &TableModel::edit_error, this, &TableViewPanel::on_cell_edit_error);

    // Left: table list
    table_list_ = new QListWidget;
    table_list_->setFixedWidth(200);
    connect(table_list_, &QListWidget::itemClicked,
            this, &TableViewPanel::on_table_selected);

    // Filter bar
    filter_edit_ = new QLineEdit;
    filter_edit_->setPlaceholderText("Filter rows…");
    connect(filter_edit_, &QLineEdit::textChanged,
            this, &TableViewPanel::on_filter_changed);

    // Table view
    table_view_ = new QTableView;
    table_view_->setModel(model_);
    table_view_->horizontalHeader()->setStretchLastSection(true);
    table_view_->setAlternatingRowColors(true);
    table_view_->setSortingEnabled(false); // sorting requires proxy model

    auto* null_action = new QAction("Set to NULL", table_view_);
    connect(null_action, &QAction::triggered, this, [this] { model_->set_null(table_view_->currentIndex()); });
    table_view_->addAction(null_action);
    table_view_->setContextMenuPolicy(Qt::ActionsContextMenu);

    row_count_label_ = new QLabel("No table loaded");

    auto* right_layout = new QVBoxLayout;
    right_layout->addWidget(filter_edit_);
    right_layout->addWidget(table_view_);
    right_layout->addWidget(row_count_label_);
    auto* right_widget = new QWidget;
    right_widget->setLayout(right_layout);

    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(table_list_);
    splitter->addWidget(right_widget);
    splitter->setStretchFactor(1, 1);

    auto* main_layout = new QVBoxLayout(this);
    main_layout->setContentsMargins(0, 0, 0, 0);
    main_layout->addWidget(splitter);
}

void TableViewPanel::refresh_table_list() {
    table_list_->clear();
    if (!db_.is_open()) return;
    for (const auto& name : db_.table_names()) {
        // Hide internal bookkeeping tables.
        if (name.starts_with("_")) continue;
        table_list_->addItem(QString::fromStdString(name));
    }
}

void TableViewPanel::load_table(const std::string& table) {
    {
        const QSignalBlocker block(filter_edit_);
        filter_edit_->clear();
    }
    model_->load(table);
    row_count_label_->setText(
        QString("%1 rows").arg(model_->rowCount()));
}

void TableViewPanel::on_table_selected(QListWidgetItem* item) {
    load_table(item->text().toStdString());
}

void TableViewPanel::on_filter_changed(const QString& text) {
    // Very simple full-text filter: re-query with a LIKE on every column.
    if (!db_.is_open() || model_->current_table().empty()) return;
    std::string where;
    if (!text.isEmpty()) {
        auto cols = db_.column_names(model_->current_table());
        for (size_t i = 0; i < cols.size(); ++i) {
            if (i > 0) where += " OR ";
            where += "CAST(" + DbManager::quoted(cols[i]) + " AS TEXT) LIKE '%" +
                     QString(text).replace("'", "''").toStdString() + "%'";
        }
    }
    model_->load(model_->current_table(), where);
    row_count_label_->setText(
        QString("%1 rows").arg(model_->rowCount()));
}

void TableViewPanel::on_cell_edit_error(const QString& msg) {
    emit status_message("Edit failed: " + msg);
    QMessageBox::warning(this, "Edit Error", msg);
}

} // namespace cdclient_manager
