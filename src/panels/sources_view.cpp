#include "sources_view.h"

#include <QHeaderView>
#include <QVBoxLayout>

namespace cdclient_manager {

SourcesView::SourcesView(DbManager& db, Names& names, QWidget* parent) : QWidget(parent), db_(db), names_(names) {
    about_ = new QLabel;
    about_->setWordWrap(true);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"From", "Chance", "", "Number"});
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c : {1, 2, 3}) tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    tree_->headerItem()->setToolTip(1, "Of at least one, each time. The game's server is not public: this is how DarkflameServer draws loot.");
    tree_->setAlternatingRowColors(true);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const std::string table = item->data(0, Qt::UserRole).toString().toStdString();
        if (!table.empty()) emit open_record(table, item->data(3, Qt::DisplayRole).toLongLong());
    });
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(about_);
    layout->addWidget(tree_);
}

void SourcesView::show_item(qlonglong lot) {
    tree_->clear();
    const auto sources = lot >= 0 && db_.is_open() ? item_sources(db_, lot) : std::vector<ItemSource>();
    QTreeWidgetItem* group = nullptr;
    QString how;
    for (const ItemSource& s : sources) {
        if (!group || how != s.how) {
            how = s.how;
            group = new QTreeWidgetItem(tree_, {how});
            QFont bold = tree_->font();
            bold.setBold(true);
            group->setFont(0, bold);
        }
        auto* item = new QTreeWidgetItem(group);
        const QString name = s.table.empty() ? QString() : names_.name(s.table, s.key);
        item->setText(0, !name.isEmpty() ? name : s.table.empty() ? s.detail : s.table == "Objects" ? QString("Object %1, without a name or not there").arg(s.key) : s.table == "Activities" ? QString("Activity %1").arg(s.key) : QString("Mission %1").arg(s.key));
        if (s.chance >= 0) {
            const double percent = s.chance * 100;
            item->setText(1, percent > 0 && percent < 0.01 ? "under 0.01 %" : QString::number(percent, 'f', percent < 10 ? 2 : 1) + " %");
            item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        }
        if (!s.table.empty()) {
            item->setText(2, s.detail);
            item->setData(3, Qt::DisplayRole, s.key);
            item->setData(0, Qt::UserRole, QString::fromStdString(s.table));
        }
    }
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto* top = tree_->topLevelItem(i);
        top->setText(0, QString("%1 (%2)").arg(top->text(0)).arg(top->childCount()));
        top->setExpanded(true);
    }
    about_->setText(sources.empty() ? "Nothing in the database gives this. A script still can."
                                    : "Double-click opens it. Scripts can give items too; the database does not show that.");
}

} // namespace cdclient_manager
