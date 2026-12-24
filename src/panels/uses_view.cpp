#include "uses_view.h"
#include "core/client_files.h"
#include "record_panel.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMenu>
#include <QVBoxLayout>
#include <map>

namespace resource_manager {

namespace {
enum Role { OwnerRole = Qt::UserRole, KeyRole, TableRole, RowRole };
constexpr int kShown = 500;  // in one group
struct Busy {
    Busy() { QApplication::setOverrideCursor(Qt::WaitCursor); }
    ~Busy() { QApplication::restoreOverrideCursor(); }
};
QString thing(Names& names, const std::string& table, qlonglong key) {
    const QString name = names.name(table, key);
    return QString("%1 %2").arg(table == "SkillBehavior" ? "Skill" : table == "BehaviorTemplate" ? "Behavior" : QString::fromStdString(table)).arg(key) + (name.isEmpty() ? "" : ": " + name);
}
} // namespace

UsesView::UsesView(DbManager& db, Names& names, QWidget* parent) : QWidget(parent), db_(db), names_(names) {
    about_ = new QLabel;
    about_->setWordWrap(true);
    back_ = new QPushButton("Back");
    files_ = new QPushButton("Look in scripts and zones too");
    connect(back_, &QPushButton::clicked, this, &UsesView::back);
    connect(files_, &QPushButton::clicked, this, &UsesView::look_in_files);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"What", "Named in", "Value"});
    tree_->header()->setStretchLastSection(true);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    tree_->setColumnWidth(0, 430);
    tree_->setColumnWidth(1, 250);
    tree_->setAlternatingRowColors(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { activate(item); });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        auto* item = tree_->itemAt(at);
        if (!item || item->data(0, TableRole).toString().isEmpty()) return;
        QMenu menu;
        const std::string table = item->data(0, TableRole).toString().toStdString();
        const qlonglong row = item->data(0, RowRole).toLongLong();
        menu.addAction("Show the row in the tables", this, [=, this] { emit go_to_row(table, row); });
        menu.exec(tree_->viewport()->mapToGlobal(at));
    });
    auto* top = new QHBoxLayout;
    top->addWidget(back_);
    top->addWidget(about_, 1);
    top->addWidget(files_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(tree_);
}

void UsesView::show_thing(const std::string& table, qlonglong key) {
    path_ = {{table, key}};
    fill();
}

void UsesView::back() {
    if (path_.size() < 2) return;
    path_.pop_back();
    fill();
}

QTreeWidgetItem* UsesView::group(const QString& title) {
    auto* g = new QTreeWidgetItem(tree_, {title});
    QFont bold = tree_->font();
    bold.setBold(true);
    g->setFont(0, bold);
    g->setExpanded(true);
    return g;
}

void UsesView::fill() {
    tree_->clear();
    const auto& [table, key] = path_.back();
    back_->setVisible(path_.size() > 1);
    files_->setEnabled(key > 0);
    files_->setVisible(table == "SkillBehavior" || table == "Objects" || table == "BehaviorTemplate" || table == "Missions");
    if (key <= 0 || !db_.is_open()) {
        about_->clear();
        return;
    }
    Busy busy;
    std::map<std::string, std::vector<Use>> by;
    size_t count = 0;
    for (Use& u : uses_of(db_, names_, table, key)) {
        ++count;
        by[u.table + "." + u.column].push_back(std::move(u));
    }
    if (table == "BehaviorTemplate")
        if (const auto skills = skills_with_behavior(db_, key); !skills.empty()) {
            auto* g = group(QString("Skills that run it, also by way of other behaviors (%1)").arg(skills.size()));
            for (size_t i = 0; i < skills.size() && i < kShown; ++i) {
                auto* item = new QTreeWidgetItem(g, {thing(names_, "SkillBehavior", skills[i])});
                item->setData(0, OwnerRole, "SkillBehavior");
                item->setData(0, KeyRole, skills[i]);
            }
        }
    for (const auto& [where, uses] : by) {
        auto* g = group(QString("%1 (%2)").arg(QString::fromStdString(uses.front().table)).arg(uses.size()));
        g->setText(1, QString::fromStdString(uses.front().column));
        int shown = 0;
        for (const Use& u : uses) {
            if (shown++ == kShown) {
                new QTreeWidgetItem(g, {QString("… and %1 more").arg(uses.size() - kShown)});
                break;
            }
            auto* item = new QTreeWidgetItem(g, {u.title, QString::fromStdString(u.table + "." + u.column), u.value});
            item->setToolTip(2, u.value);
            item->setData(0, OwnerRole, QString::fromStdString(u.owner));
            item->setData(0, KeyRole, u.key);
            item->setData(0, TableRole, QString::fromStdString(u.table));
            item->setData(0, RowRole, static_cast<qlonglong>(u.rowid));
        }
    }
    if (tree_->topLevelItemCount() > 8)
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) tree_->topLevelItem(i)->setExpanded(false);
    about_->setText((path_.size() > 1 ? thing(names_, table, key) + ".  " : QString()) +
                    (count ? QString("%1 in the database. Double-click opens it; a behavior shows its own uses.").arg(count == 1 ? QString("1 place") : QString("%1 places").arg(count)) : QString("Nothing in the database names it.")));
}

void UsesView::look_in_files() {
    if (path_.empty() || path_.back().second <= 0) return;
    const QString res = res_folder(db_.path());
    if (res.isEmpty()) {
        about_->setText("The client's res folder is not known: choose it in the Preview tab of any object.");
        return;
    }
    Busy busy;
    const auto& [table, key] = path_.back();
    QTreeWidgetItem *sure = nullptr, *maybe = nullptr;
    int counts[2] = {0, 0};
    for (const NumberUse& u : file_uses(res, table, key)) {
        auto*& g = u.changed ? sure : maybe;
        if (!g) g = group(QString());
        if (++counts[u.changed ? 0 : 1] <= kShown) {
            auto* item = new QTreeWidgetItem(g, {u.file, u.where, u.text});
            item->setToolTip(0, u.file);
            item->setToolTip(2, u.text);
        }
    }
    if (sure) sure->setText(0, QString("Files of the client (%1)").arg(counts[0]));
    if (maybe) maybe->setText(0, QString("Scripts with this number; it may mean something else (%1)").arg(counts[1]));
    files_->setEnabled(false);  // until another thing is shown
    about_->setText(about_->text() + QString(" Files: %1%2.").arg(counts[0]).arg(counts[1] ? QString(", and %1 that may mean it").arg(counts[1]) : QString()));
}

void UsesView::activate(QTreeWidgetItem* item) {
    const std::string owner = item->data(0, OwnerRole).toString().toStdString();
    const qlonglong key = item->data(0, KeyRole).toLongLong();
    if (owner == "BehaviorTemplate") {
        path_.emplace_back(owner, key);
        fill();
    } else if (!owner.empty() && (RecordPanel::shows(owner) || item->data(0, TableRole).toString().isEmpty())) {
        emit open_record(owner, key);
    } else if (const QString table = item->data(0, TableRole).toString(); !table.isEmpty()) {
        emit go_to_row(table.toStdString(), item->data(0, RowRole).toLongLong());
    }
}

} // namespace resource_manager
