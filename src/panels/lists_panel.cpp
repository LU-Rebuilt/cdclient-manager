#include "lists_panel.h"

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMenu>
#include <QPushButton>
#include <QSaveFile>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>

namespace cdclient_manager {

void ListModel::set(ListRows list) {
    beginResetModel();
    list_ = std::move(list);
    endResetModel();
}

int ListModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : static_cast<int>(list_.rows.size()); }
int ListModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : static_cast<int>(list_.columns.size()); }

QVariant ListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    const QVariant& v = list_.rows[static_cast<size_t>(index.row())][static_cast<size_t>(index.column())];
    const bool number = v.typeId() == QMetaType::LongLong || v.typeId() == QMetaType::Double;
    if (role == Qt::UserRole) return v;
    if (role == Qt::DisplayRole) return v.isValid() ? DbManager::display(v) : QString();
    if (role == Qt::ToolTipRole && !number) return v;
    if (role == Qt::TextAlignmentRole && number) return QVariant(Qt::AlignRight | Qt::AlignVCenter);
    return {};
}

QVariant ListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole) return {};
    return orientation == Qt::Horizontal ? QVariant(list_.columns[static_cast<size_t>(section)].title) : QVariant(section + 1);
}

bool ListOrder::lessThan(const QModelIndex& a, const QModelIndex& b) const {
    const QVariant x = a.data(Qt::UserRole), y = b.data(Qt::UserRole);
    auto kind = [](const QVariant& v) { return !v.isValid() ? 0 : v.typeId() == QMetaType::QString ? 2 : 1; };
    if (kind(x) != kind(y)) return kind(x) < kind(y);
    if (kind(x) == 1) return x.toDouble() < y.toDouble();
    return QString::compare(x.toString(), y.toString(), Qt::CaseInsensitive) < 0;
}

ListsPanel::ListsPanel(Editor& editor, Names& names, QWidget* parent) : QWidget(parent), editor_(editor), names_(names) {
    model_ = new ListModel(this);
    order_ = new ListOrder(this);
    order_->setSourceModel(model_);
    order_->setFilterKeyColumn(-1);
    order_->setFilterCaseSensitivity(Qt::CaseInsensitive);

    choice_ = new QTreeWidget;
    choice_->setHeaderHidden(true);
    for (size_t i = 0; i < lists().size(); ++i) {
        const ListInfo& list = lists()[i];
        QTreeWidgetItem* group = nullptr;
        for (int g = 0; g < choice_->topLevelItemCount(); ++g)
            if (choice_->topLevelItem(g)->text(0) == list.group) group = choice_->topLevelItem(g);
        if (!group) {
            group = new QTreeWidgetItem(choice_, {list.group});
            group->setFlags(Qt::ItemIsEnabled);
        }
        auto* item = new QTreeWidgetItem(group, {list.title});
        item->setData(0, Qt::UserRole, static_cast<int>(i));
        item->setToolTip(0, list.about);
    }
    choice_->expandAll();
    choice_->setCurrentItem(choice_->topLevelItem(0)->child(0));
    connect(choice_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item && item->parent()) show_list(item->data(0, Qt::UserRole).toInt());
    });

    about_ = new QLabel;
    about_->setWordWrap(true);
    filter_ = new QLineEdit;
    filter_->setPlaceholderText("Filter rows: any column contains…");
    filter_->setClearButtonEnabled(true);
    auto* wait = new QTimer(this);  // not on every letter: the longest list has 97,000 rows
    wait->setSingleShot(true);
    wait->setInterval(300);
    connect(filter_, &QLineEdit::textChanged, wait, qOverload<>(&QTimer::start));
    connect(wait, &QTimer::timeout, this, [this] { filter(filter_->text()); });

    view_ = new QTableView;
    view_->setModel(order_);
    view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view_->setAlternatingRowColors(true);
    view_->horizontalHeader()->setSortIndicatorClearable(true);
    view_->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    view_->setSortingEnabled(true);
    view_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view_, &QTableView::doubleClicked, this, &ListsPanel::open_at);
    connect(view_, &QTableView::customContextMenuRequested, this, &ListsPanel::context_menu);

    count_ = new QLabel;
    auto* csv = new QPushButton("Save as .csv…");
    csv->setToolTip("The rows shown, in this order");
    connect(csv, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, "Save the list", QString(lists()[static_cast<size_t>(current_)].title) + ".csv", "Table (*.csv)");
        if (path.isEmpty()) return;
        try {
            save_csv(path);
            emit status_message("Saved " + path);
        } catch (const DbError& e) {
            emit editor_.failed(QString::fromUtf8(e.what()));
        }
    });
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(csv);
    bottom->addWidget(new QLabel("Double-click opens the object"));
    bottom->addStretch();
    bottom->addWidget(count_);

    auto* right = new QWidget;
    auto* right_layout = new QVBoxLayout(right);
    right_layout->setContentsMargins(0, 0, 0, 0);
    right_layout->addWidget(about_);
    right_layout->addWidget(filter_);
    right_layout->addWidget(view_);
    right_layout->addLayout(bottom);
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(choice_);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({220, 1000});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter);

    auto* later = new QTimer(this);  // once for all steps in a row
    later->setSingleShot(true);
    later->setInterval(200);
    connect(later, &QTimer::timeout, this, &ListsPanel::reload);
    connect(&editor_, &Editor::changed, later, qOverload<>(&QTimer::start));
}

void ListsPanel::reload() {
    stale_ = true;
    if (isVisible()) read();
}

void ListsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (stale_) read();
}

void ListsPanel::show_list(int index) {
    current_ = index;
    view_->sortByColumn(-1, Qt::AscendingOrder);
    {
        const QSignalBlocker block(filter_);
        filter_->clear();
    }
    order_->setFilterFixedString({});
    read();
    view_->horizontalHeader()->setResizeContentsPrecision(50);
    view_->resizeColumnsToContents();
    for (int c = 0; c < order_->columnCount(); ++c)
        if (view_->columnWidth(c) > 520) view_->setColumnWidth(c, 520);
}

void ListsPanel::read() {
    if (!editor_.db().is_open()) return;
    const ListInfo& list = lists()[static_cast<size_t>(current_)];
    about_->setText(list.about);
    stale_ = false;
    const bool first = model_->columnCount() == 0;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        model_->set(read_list(editor_.db(), names_, list));
    } catch (const DbError& e) {  // no message box: it may come while the window is drawn
        model_->set({});
        about_->setText("This database does not have what the list needs: " + QString::fromUtf8(e.what()));
    }
    QApplication::restoreOverrideCursor();
    if (first) {
        view_->horizontalHeader()->setResizeContentsPrecision(50);
        view_->resizeColumnsToContents();
    }
    update_count();
}

void ListsPanel::filter(const QString& text) {
    order_->setFilterFixedString(text);
    update_count();
}

void ListsPanel::update_count() {
    const int shown = order_->rowCount(), all = model_->rowCount();
    count_->setText(shown == all ? QString("%1 rows").arg(all) : QString("%1 of %2 rows").arg(shown).arg(all));
}

std::pair<std::string, qlonglong> ListsPanel::meant_by(const QModelIndex& shown) const {
    const QModelIndex at = order_->mapToSource(shown);
    if (!at.isValid()) return {};
    const auto& columns = model_->list().columns;
    const auto& row = model_->list().rows[static_cast<size_t>(at.row())];
    auto refers = [&](size_t c) { return !columns[c].refers.empty() && columns[c].refers != "component_type" && row[c].isValid(); };
    size_t c = static_cast<size_t>(at.column());
    if (!refers(c) && c > 0 && refers(c - 1)) --c;  // its name
    if (!refers(c)) c = 0;
    if (!refers(c)) return {};
    return {columns[c].refers, row[c].toLongLong()};
}

void ListsPanel::open_at(const QModelIndex& shown) {
    const auto [table, key] = meant_by(shown);
    if (!table.empty()) emit open_record(table, key);
}

void ListsPanel::context_menu(const QPoint& pos) {
    const QModelIndex at = view_->indexAt(pos);
    if (!at.isValid()) return;
    QMenu menu;
    if (const auto [table, key] = meant_by(at); !table.empty()) {
        const QString name = names_.name(table, key);
        menu.addAction(QString("Open %1 %2").arg(QString::fromStdString(table)).arg(key) + (name.isEmpty() ? "" : ": " + name), this,
                       [this, at = QPersistentModelIndex(at)] { if (at.isValid()) open_at(at); });
    }
    menu.addAction("Copy", this, [text = at.data().toString()] { QApplication::clipboard()->setText(text); });
    menu.exec(view_->viewport()->mapToGlobal(pos));
}

void ListsPanel::save_csv(const QString& path) const {
    QString out;
    auto line = [&](auto cell) {
        for (int c = 0; c < order_->columnCount(); ++c) {
            QString text = cell(c);
            if (text.contains(',') || text.contains('"') || text.contains('\n') || text.contains('\r')) text = '"' + text.replace("\"", "\"\"") + '"';
            out += (c ? "," : "") + text;
        }
        out += "\r\n";
    };
    line([&](int c) { return order_->headerData(c, Qt::Horizontal).toString(); });
    for (int r = 0; r < order_->rowCount(); ++r) line([&](int c) { return order_->index(r, c).data().toString(); });
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write("\xEF\xBB\xBF" + out.toUtf8()) < 0 || !file.commit())  // the mark: Excel reads UTF-8 by it
        throw DbError("Could not write " + path.toStdString() + ": " + file.errorString().toStdString());
}

} // namespace cdclient_manager
