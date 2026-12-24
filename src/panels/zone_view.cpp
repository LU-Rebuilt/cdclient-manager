#include "zone_view.h"
#include "core/client_files.h"

#include <QApplication>
#include <QFileInfo>
#include <QDateTime>
#include <QHeaderView>
#include <QPainter>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>

namespace cdclient_manager {

ZoneMap::ZoneMap(QWidget* parent) : QWidget(parent) { setMinimumWidth(220); }

QRectF ZoneMap::frame(const std::vector<QPointF>& places) {
    // From the middle 96 of 100 on, half as far again to each side
    auto range = [&](auto of) {
        std::vector<double> v;
        for (const QPointF& p : places) v.push_back(of(p));
        std::sort(v.begin(), v.end());
        const size_t cut = v.size() / 50;
        const double low = v[cut], high = v[v.size() - 1 - cut], more = std::max((high - low) / 2, 1.0);
        // and no further than there is something
        return std::pair(*std::lower_bound(v.begin(), v.end(), low - more), *(std::upper_bound(v.begin(), v.end(), high + more) - 1));
    };
    if (places.empty()) return {};
    const auto [left, right] = range([](const QPointF& p) { return p.x(); });
    const auto [top, bottom] = range([](const QPointF& p) { return p.y(); });
    return {QPointF(left, top), QPointF(right, bottom)};
}

void ZoneMap::show_places(std::vector<QPointF> all) {
    all_ = std::move(all);
    frame_ = frame(all_);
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
    const QRectF box = frame_;
    const QRectF room = QRectF(rect()).adjusted(14, 14, -14, -28);
    const double scale = std::min(room.width() / std::max(box.width(), 1.0), room.height() / std::max(box.height(), 1.0));
    // As in the outline of a property: x to the right, z down
    // What is outside is drawn at the edge
    auto at = [&](const QPointF& a) {
        return room.center() + (QPointF(std::clamp(a.x(), box.left(), box.right()), std::clamp(a.y(), box.top(), box.bottom())) - box.center()) * scale;
    };
    const auto outside = std::count_if(all_.begin(), all_.end(), [&](const QPointF& a) { return a.x() < box.left() || a.x() > box.right() || a.y() < box.top() || a.y() > box.bottom(); });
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
               QString("%1 x %2 from above").arg(qRound(box.width())).arg(qRound(box.height())) +
                   (outside ? QString(", %1 far outside, drawn at the edge").arg(outside) : ""));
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

ObjectZonesView::ObjectZonesView(DbManager& db, Names& names, QWidget* parent) : QWidget(parent), db_(db), names_(names) {
    about_ = new QLabel;
    about_->setWordWrap(true);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Zone", "Places", "How", "Number"});
    tree_->setRootIsDecorated(false);
    tree_->setAlternatingRowColors(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c : {1, 2, 3}) tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    connect(tree_, &QTreeWidget::currentItemChanged, this, &ObjectZonesView::choose);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit open_record("ZoneTable", item->data(3, Qt::DisplayRole).toLongLong()); });
    map_ = new ZoneMap;
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(tree_);
    splitter->addWidget(map_);
    splitter->setSizes({560, 500});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(about_);
    layout->addWidget(splitter, 1);
}

void ObjectZonesView::show_object(qlonglong object) {
    const qlonglong zone = object == object_ && tree_->currentItem() ? tree_->currentItem()->data(3, Qt::DisplayRole).toLongLong() : -1;
    object_ = object;
    const QString res = res_folder(db_.path());
    QApplication::setOverrideCursor(Qt::WaitCursor);  // the first time all zones are read
    places_ = object >= 0 && !res.isEmpty() ? atlas_.places_of(db_, res, object) : std::vector<ZoneAtlas::Place>();
    const size_t known = res.isEmpty() ? 0 : atlas_.zones(db_, res).size();
    QApplication::restoreOverrideCursor();
    QTreeWidgetItem* again = nullptr;
    {
        const QSignalBlocker block(tree_);
        tree_->clear();
        for (const auto& p : places_) {
            QStringList how;
            if (p.placed) how << QString("%1 placed").arg(p.placed);
            if (p.spawners) how << (p.spawners == 1 ? QString("1 spawner") : QString("%1 spawners").arg(p.spawners));
            if (p.network_places) how << (p.network_places == 1 ? QString("1 place of a spawner network") : QString("%1 places of spawner networks").arg(p.network_places));
            const QString name = names_.name("ZoneTable", p.entry.zone);
            auto* item = new QTreeWidgetItem(tree_, {name.isEmpty() ? QString("Zone %1").arg(p.entry.zone) : name, {}, how.join(", ")});
            item->setData(1, Qt::DisplayRole, p.placed + p.spawners + p.network_places);
            item->setData(3, Qt::DisplayRole, p.entry.zone);
            if (!again || p.entry.zone == zone) again = item;
        }
        if (again) tree_->setCurrentItem(again);
    }
    tree_->parentWidget()->setVisible(!places_.empty());
    about_->setAlignment(places_.empty() ? Qt::AlignTop | Qt::AlignLeft : Qt::AlignVCenter | Qt::AlignLeft);
    about_->setText(res.isEmpty() ? QString("The client's res folder is not known: choose it in the Preview tab.")
                    : !known      ? QString("The client's folder has no zone files. They must be unpacked.")
                    : places_.empty() ? QString("It is in none of the %1 zones whose files the client has. A script, a skill or another object can still make it.").arg(known)
                                      : QString("From the files of %1 zones. Double-click opens the zone. Scripts, skills and other objects can make more of it.").arg(known));
    choose();
}

void ObjectZonesView::choose() {
    const int row = tree_->currentItem() ? tree_->indexOfTopLevelItem(tree_->currentItem()) : -1;
    std::vector<QPointF> all, here;
    if (row >= 0 && row < static_cast<int>(places_.size()))
        for (const Placement& p : places_[static_cast<size_t>(row)].entry.file->placements) {
            all.emplace_back(p.x, p.z);
            if (p.lot == object_) here.emplace_back(p.x, p.z);
        }
    map_->show_places(std::move(all));
    map_->choose(std::move(here));
}

} // namespace cdclient_manager
