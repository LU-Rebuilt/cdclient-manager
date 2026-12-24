#include "animations_view.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <map>

namespace resource_manager {

namespace {
struct Column { const char *title, *name, *tip; };
const Column kColumns[] = {
    {"When", "animation_type", "The game and scripts ask for an animation by this name"},
    {"Animation", "animation_name", "The name of the sequence in the model's .kf files"},
    {"Weight", "chance_to_play", "How often, against the other rows with the same \"When\" in the group"},
    {"Seconds", "animation_length", ""},
    {"Loops from", "min_loops", "How often it plays: from this to that many times. 0 and 0: once. -1 and 1: once, then it stays until something else plays.\n"
                                "9999: without end"},
    {"to", "max_loops", "See \"Loops from\""},
    {"Face", "face_animation_name", "What the minifig's face does meanwhile. A number after a comma is the delay in seconds: \"happy,.78\""},
    {"Priority", "priority", ""},
};
constexpr int kRow = Qt::UserRole;
constexpr int kShare = static_cast<int>(std::size(kColumns));  // the last column, computed
} // namespace

std::vector<qlonglong> animation_groups(DbManager& db, qlonglong object) {
    std::vector<qlonglong> out;
    static const QRegularExpression number("\\d+");
    try {
        const QString text = db.first("SELECT r.animationGroupIDs FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id"
                                      " WHERE c.id=? AND c.component_type=2 LIMIT 1;", {object}).toString();
        for (auto it = number.globalMatch(text); it.hasNext();)
            if (const qlonglong id = it.next().captured().toLongLong(); std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    } catch (const DbError&) {}  // a version without that column
    return out;
}

AnimationsView::AnimationsView(Editor& editor, Names& names, QWidget* parent) : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
    about_ = new QLabel;
    about_->setWordWrap(true);
    tree_ = new QTreeWidget;
    QStringList titles;
    for (const Column& c : kColumns) titles << c.title;
    titles << "Share";
    tree_->setHeaderLabels(titles);
    for (int c = 0; c < kShare; ++c) tree_->headerItem()->setToolTip(c, kColumns[c].tip);
    tree_->headerItem()->setToolTip(kShare, "How often the game picks this row when it wants such an animation");
    tree_->setAlternatingRowColors(true);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setColumnWidth(0, 160);
    tree_->setColumnWidth(1, 200);
    for (int c = 2; c < titles.size(); ++c) tree_->setColumnWidth(c, c == 6 ? 85 : 62);
    tree_->header()->moveSection(kShare, 3);  // beside the weight
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) { if (item->parent() && column != kShare) tree_->editItem(item, column); });
    connect(tree_, &QTreeWidget::itemChanged, this, &AnimationsView::edited);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, &AnimationsView::chosen);
    add_ = new QPushButton("Add one like this");
    remove_ = new QPushButton("Remove");
    connect(add_, &QPushButton::clicked, this, [this] { add_like(tree_->currentItem()); });
    connect(remove_, &QPushButton::clicked, this, [this] {
        if (auto* item = tree_->currentItem(); item && item->parent()) editor_.remove("Animations", {item->data(0, kRow).toLongLong()});
    });
    preview_ = new PreviewView(db_);
    auto* left = new QWidget;
    auto* side = new QVBoxLayout(left);
    side->setContentsMargins(0, 0, 0, 0);
    side->addWidget(about_);
    side->addWidget(tree_, 1);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add_);
    buttons->addWidget(remove_);
    buttons->addStretch();
    side->addLayout(buttons);
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(left);
    splitter->addWidget(preview_);
    splitter->setStretchFactor(0, 1);
    splitter->setSizes({780, 360});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter);
}

void AnimationsView::show_object(qlonglong object) {
    const bool same = object == object_;
    const QVariant row = same && tree_->currentItem() ? tree_->currentItem()->data(0, kRow) : QVariant();
    object_ = object;
    filling_ = true;
    tree_->clear();
    const auto groups = object >= 0 && db_.is_open() ? animation_groups(db_, object) : std::vector<qlonglong>();
    // How many models use each group
    std::map<qlonglong, int> users;
    if (!groups.empty()) {
        static const QRegularExpression number("\\d+");
        db_.query("SELECT r.animationGroupIDs, COUNT(DISTINCT c.id) FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id"
                  " WHERE c.component_type=2 AND r.animationGroupIDs<>'' GROUP BY r.id;", [&](sqlite3_stmt* s) {
            for (auto it = number.globalMatch(db_.text(s, 0)); it.hasNext();) users[it.next().captured().toLongLong()] += sqlite3_column_int(s, 1);
        });
    }
    QTreeWidgetItem* again = nullptr;
    for (qlonglong group : groups) {
        auto* top = new QTreeWidgetItem(tree_);
        std::string list;
        for (const Column& c : kColumns) list += ", " + DbManager::quoted(c.name);
        db_.query("SELECT rowid" + list + " FROM Animations WHERE animationGroupID=? ORDER BY animation_type COLLATE NOCASE, chance_to_play DESC, rowid;", [&](sqlite3_stmt* s) {
            auto* item = new QTreeWidgetItem(top);
            item->setData(0, kRow, static_cast<qlonglong>(sqlite3_column_int64(s, 0)));
            for (int c = 0; c < static_cast<int>(std::size(kColumns)); ++c) {
                const QVariant v = db_.value(s, c + 1);
                item->setText(c, v.isValid() ? DbManager::display(v) : QString());
                item->setToolTip(c, item->text(c));
            }
            item->setFlags(item->flags() | Qt::ItemIsEditable);
            if (row.isValid() && item->data(0, kRow) == row) again = item;
        }, {group});
        const QString name = names_.name("AnimationIndex", group);
        top->setText(0, QString("Group %1%2: %3, used by %4").arg(group).arg(name.isEmpty() ? "" : " \"" + name + "\"", top->childCount() ? QString("%1 animations").arg(top->childCount()) : QString("no animations"),
                                                                       users[group] == 1 ? QString("this object only") : QString("%1 objects").arg(users[group])));
        top->setFirstColumnSpanned(true);
        QFont bold = tree_->font();
        bold.setBold(true);
        top->setFont(0, bold);
        top->setExpanded(true);
    }
    // The first group with an animation of the kind wins; one of length 0 sends the game on to the
    // next group. Within a group the weights count against their sum.
    std::map<QString, int> taken;
    for (int g = 0; g < tree_->topLevelItemCount(); ++g) {
        auto* top = tree_->topLevelItem(g);
        std::map<QString, std::vector<QTreeWidgetItem*>> kinds;
        for (int i = 0; i < top->childCount(); ++i) kinds[top->child(i)->text(0).toLower()].push_back(top->child(i));
        for (const auto& [kind, items] : kinds) {
            if (const auto first = taken.find(kind); first != taken.end()) {
                for (auto* item : items) {
                    for (int c = 0; c <= kShare; ++c) item->setForeground(c, Qt::gray);
                    item->setText(kShare, "not used");
                    item->setToolTip(kShare, QString("Group %1 comes first").arg(groups[static_cast<size_t>(first->second)]));
                }
                continue;
            }
            double sum = 0;
            bool goes_on = false;
            for (auto* item : items) {
                sum += std::max(item->text(2).toDouble(), 0.0);
                goes_on |= item->text(3).toDouble() == 0;
            }
            for (size_t i = 0; i < items.size(); ++i) {
                const double share = sum > 0 ? std::max(items[i]->text(2).toDouble(), 0.0) / sum : 0;
                items[i]->setText(kShare, sum > 0 ? QString::number(share * 100, 'f', share < 0.1 && share > 0 ? 1 : 0) + " %" : QString("all weights are 0"));
            }
            if (!goes_on) taken[kind] = g;
        }
    }
    if (again) tree_->setCurrentItem(again);
    filling_ = false;
    about_->setText(groups.empty() ? "This object has no animation group. Its model can still move by itself."
                                   : "Click a row to play it, double-click a cell to change it. Of several groups, the first that has an animation of the kind is used. A change is for every object that uses the group.");
    preview_->show_object(object);
    add_->setEnabled(again);
    remove_->setEnabled(again);
}

void AnimationsView::chosen() {
    if (filling_) return;
    auto* item = tree_->currentItem();
    const bool row = item && item->parent();
    add_->setEnabled(row);
    remove_->setEnabled(row);
    if (row) preview_->play_named(item->text(1));
}

void AnimationsView::edited(QTreeWidgetItem* item, int column) {
    if (filling_ || !item->parent() || column >= kShare) return;
    const qlonglong rowid = item->data(0, kRow).toLongLong();
    const std::string name = kColumns[column].name;
    try {
        const QVariant now = db_.first("SELECT " + DbManager::quoted(name) + " FROM Animations WHERE rowid=?;", {rowid});
        if (item->text(column) == (now.isValid() ? DbManager::display(now) : QString())) return;
        for (const ColumnInfo& c : db_.columns("Animations"))
            if (c.name == name && editor_.set("Animations", rowid, name, item->text(column).isEmpty() ? QVariant() : DbManager::from_text(c, item->text(column)))) return;
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
    }
    QTimer::singleShot(0, this, [this] { show_object(object_); });  // what is stored
}

bool AnimationsView::add_like(QTreeWidgetItem* row) {
    if (!row || !row->parent()) return false;
    const qlonglong rowid = row->data(0, kRow).toLongLong();
    return editor_.run("Add animation", [&](Batch& b) { b.duplicate("Animations", rowid); });
}

} // namespace resource_manager
