#include "zone_view.h"
#include "core/client_files.h"

#include <QFileInfo>
#include <QDateTime>
#include <QHeaderView>
#include <QPainter>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>

namespace cdclient_manager {

ZoneMap::ZoneMap(QWidget* parent) : QWidget(parent) { setMinimumWidth(220); }

void ZoneMap::show_places(std::vector<QPointF> all) {
    all_ = std::move(all);
    chosen_.clear();
    update();
}

void ZoneMap::choose(std::vector<QPointF> chosen) {
    chosen_ = std::move(chosen);
    update();
}

void ZoneMap::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    if (all_.empty()) return;
    QRectF box(all_.front(), QSizeF(0, 0));
    for (const QPointF& a : all_) {
        box.setLeft(std::min(box.left(), a.x()));
        box.setRight(std::max(box.right(), a.x()));
        box.setTop(std::min(box.top(), a.y()));
        box.setBottom(std::max(box.bottom(), a.y()));
    }
    const QRectF room = QRectF(rect()).adjusted(14, 14, -14, -28);
    const double scale = std::min(room.width() / std::max(box.width(), 1.0), room.height() / std::max(box.height(), 1.0));
    // As in the outline of a property: x to the right, z down
    auto at = [&](const QPointF& a) { return room.center() + (a - box.center()) * scale; };
    const QColor ink = palette().color(QPalette::Text);
    QColor faint = ink;
    faint.setAlpha(chosen_.empty() ? 140 : 60);
    p.setPen(Qt::NoPen);
    p.setBrush(faint);
    for (const QPointF& a : all_) p.drawEllipse(at(a), 2, 2);
    p.setPen(QPen(palette().color(QPalette::Base), 1.5));
    p.setBrush(palette().color(QPalette::Highlight));
    for (const QPointF& a : chosen_) p.drawEllipse(at(a), 5, 5);
    p.setPen(ink);
    p.drawText(QRectF(rect()).adjusted(8, 0, -8, -6), Qt::AlignBottom | Qt::AlignHCenter,
               QString("%1 x %2 from above").arg(qRound(box.width())).arg(qRound(box.height())));
}

ZoneView::ZoneView(DbManager& db, Names& names, QWidget* parent) : QWidget(parent), db_(db), names_(names) {
    about_ = new QLabel;
    about_->setWordWrap(true);
    search_ = new QLineEdit;
    search_->setPlaceholderText("Name or number…");
    search_->setClearButtonEnabled(true);
    connect(search_, &QLineEdit::textChanged, this, &ZoneView::filter);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Object", "", "Places", "How", "Number"});
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setMinimumSectionSize(40);
    tree_->setColumnWidth(1, 150);
    for (int c : {2, 3, 4}) tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    tree_->setAlternatingRowColors(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, &ZoneView::choose);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (item->parent()) emit open_record("Objects", item->data(4, Qt::DisplayRole).toLongLong());
    });
    map_ = new ZoneMap;
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(tree_);
    splitter->addWidget(map_);
    splitter->setStretchFactor(0, 1);
    splitter->setSizes({800, 300});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(about_);
    layout->addWidget(search_);
    layout->addWidget(splitter, 1);
}

void ZoneView::show_zone(qlonglong zone) {
    const QString name = zone >= 0 && db_.is_open() ? db_.first("SELECT zoneName FROM ZoneTable WHERE zoneID=? LIMIT 1;", {zone}).toString() : QString();
    QString why;
    const QString res = res_folder(db_.path());
    const QString now = QString("%1|%2|%3").arg(res, name, zone_ ? QFileInfo(zone_->path).lastModified().toString(Qt::ISODateWithMs) : QString());
    if (!zone_ || read_ != now) {
        zone_ = read_zone(res, name, &why);
        read_ = QString("%1|%2|%3").arg(res, name, zone_ ? QFileInfo(zone_->path).lastModified().toString(Qt::ISODateWithMs) : QString());
    }
    tree_->clear();
    std::vector<QPointF> all;
    search_->setVisible(zone_.has_value());
    tree_->parentWidget()->setVisible(zone_.has_value());
    if (!zone_) {
        about_->setText(why);
        about_->setAlignment(Qt::AlignTop);
        return;
    }
    const auto objects = objects_in(db_, names_, *zone_);
    QTreeWidgetItem* group = nullptr;
    QString kind;
    for (const ZoneObject& o : objects) {
        if (!group || kind != o.kind) {
            kind = o.kind;
            group = new QTreeWidgetItem(tree_, {kind});
            QFont bold = tree_->font();
            bold.setBold(true);
            group->setFont(0, bold);
        }
        const QString called = names_.name("Objects", o.lot);
        QStringList how;
        if (o.placed) how << (o.spawners || o.networks ? QString("%1 placed").arg(o.placed) : QString("placed"));
        if (o.spawners) how << (o.spawners == 1 ? QString("1 spawner") : QString("%1 spawners").arg(o.spawners));
        if (o.networks) how << QString("%1 at a time by %2").arg(o.maintain).arg(o.networks == 1 ? QString("a spawner network") : QString("%1 spawner networks").arg(o.networks));
        auto* item = new QTreeWidgetItem(group, {called.isEmpty() ? QString("Object %1").arg(o.lot) : called, o.about, {}, how.join(", ")});
        for (int c : {0, 1}) item->setToolTip(c, item->text(c));
        item->setData(2, Qt::DisplayRole, o.placed + o.spawners + o.network_places);
        item->setData(4, Qt::DisplayRole, o.lot);
    }
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto* top = tree_->topLevelItem(i);
        const QString title = top->text(0);
        top->setText(0, QString("%1 (%2)").arg(title).arg(top->childCount()));
        top->setExpanded(title != "Everything else" && title != "Sounds");
    }
    for (const Placement& p : zone_->placements) all.emplace_back(p.x, p.z);
    map_->show_places(std::move(all));
    QString about = QString("%1 places for objects in the %2 scenes of %3. Double-click opens an object. Scripts can put more there.")
                        .arg(zone_->placements.size()).arg(zone_->scenes).arg(QFileInfo(zone_->path).fileName());
    if (!zone_->problems.isEmpty()) about += QString("\n%1 scenes are missing or broken: %2").arg(zone_->problems.size()).arg(zone_->problems.join("; "));
    about_->setText(about);
    filter();
}

void ZoneView::filter() {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto* top = tree_->topLevelItem(i);
        bool any = false;
        for (int k = 0; k < top->childCount(); ++k) {
            auto* item = top->child(k);
            const bool fits = item->text(0).contains(search_->text(), Qt::CaseInsensitive) || item->text(4).contains(search_->text());
            item->setHidden(!fits);
            any |= fits;
        }
        top->setHidden(!any);
        if (any && !search_->text().isEmpty()) top->setExpanded(true);
    }
}

void ZoneView::choose() {
    std::vector<qlonglong> lots;
    for (QTreeWidgetItem* item : tree_->selectedItems()) {
        if (item->parent()) lots.push_back(item->data(4, Qt::DisplayRole).toLongLong());
        else for (int k = 0; k < item->childCount(); ++k) lots.push_back(item->child(k)->data(4, Qt::DisplayRole).toLongLong());
    }
    std::vector<QPointF> chosen;
    if (zone_)
        for (const Placement& p : zone_->placements)
            if (std::find(lots.begin(), lots.end(), p.lot) != lots.end()) chosen.emplace_back(p.x, p.z);
    map_->choose(std::move(chosen));
}

} // namespace cdclient_manager
