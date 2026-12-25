#include "zone_view.h"
#include "core/client_files.h"
#include "core/client_mods.h"
#include "core/own_zone.h"
#include "picker.h"
#include "place_dialog.h"

#include <QApplication>
#include <QFileInfo>
#include <QDateTime>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace resource_manager {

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
    ground_ = {};
    mark_.reset();
    zoom_ = 1;
    middle_ = frame_.center();
    update();
}

void ZoneMap::show_ground(const QImage& picture, const QRectF& area) {
    ground_ = picture;
    ground_area_ = area;
    if (all_.empty()) middle_ = (frame_ = area).center();
    update();
}

void ZoneMap::mark(std::optional<QPointF> spot, double turn) {
    mark_ = spot;
    turn_ = turn;
    update();
}

double ZoneMap::scale() const {
    const QRectF room = QRectF(rect()).adjusted(14, 14, -14, -28);
    return zoom_ * std::min(room.width() / std::max(frame_.width(), 1.0), room.height() / std::max(frame_.height(), 1.0));
}

QPointF ZoneMap::place(const QPointF& pixel) const { return middle_ - (pixel - QRectF(rect()).adjusted(14, 14, -14, -28).center()) / scale(); }

void ZoneMap::wheelEvent(QWheelEvent* event) {
    if (all_.empty() && ground_.isNull()) return;
    const QPointF under = place(event->position());
    zoom_ = std::clamp(zoom_ * std::pow(1.0015, event->angleDelta().y()), 0.5, 60.0);
    middle_ += under - place(event->position());  // it stays under the pointer
    update();
    event->accept();
}

void ZoneMap::mousePressEvent(QMouseEvent* event) {
    pressed_ = last_ = event->position();
    dragged_ = false;
}

void ZoneMap::mouseMoveEvent(QMouseEvent* event) {
    if (!(event->buttons() & Qt::LeftButton)) return;
    if (!dragged_ && (event->position() - pressed_).manhattanLength() < QApplication::startDragDistance()) return;
    dragged_ = true;
    middle_ += (event->position() - last_) / scale();
    last_ = event->position();
    update();
}

void ZoneMap::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !dragged_ && (!all_.empty() || !ground_.isNull())) emit clicked(place(event->position()));
}

void ZoneMap::mouseDoubleClickEvent(QMouseEvent*) {
    zoom_ = 1;
    middle_ = frame_.center();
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
    if (all_.empty() && ground_.isNull()) return;
    const QRectF box = frame_;
    const QRectF room = QRectF(rect()).adjusted(14, 14, -14, -28);
    const double scale = this->scale();
    auto pixel = [&](const QPointF& a) { return room.center() - (a - middle_) * scale; };
    if (!ground_.isNull()) {
        p.setOpacity(0.7);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.save();
        p.translate(room.center());
        p.scale(-scale, -scale);
        p.translate(-middle_);
        p.drawImage(ground_area_, ground_);
        p.restore();
        p.setOpacity(1);
    }
    // As the game's own map, and the outline of a property: x to the left, z up
    // What is outside is drawn at the edge
    auto at = [&](const QPointF& a) {
        return pixel({std::clamp(a.x(), box.left(), box.right()), std::clamp(a.y(), box.top(), box.bottom())});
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
    if (mark_) {
        const double t = turn_ * std::numbers::pi / 180;
        const QPointF m = pixel(*mark_), ahead(-std::sin(t), -std::cos(t)), side(ahead.y(), -ahead.x());
        p.setBrush(QColor(0xd0, 0x3b, 0x3b));
        p.setPen(QPen(Qt::white, 1.5));
        p.drawPolygon(QPolygonF{m + ahead * 20, m + ahead * 6 + side * 7, m + ahead * 6 - side * 7});
        p.drawEllipse(m, 7, 7);
    }
    p.setPen(ink);
    p.drawText(QRectF(rect()).adjusted(8, 0, -8, -6), Qt::AlignBottom | Qt::AlignHCenter,
               QString("%1 x %2 from above").arg(qRound(box.width())).arg(qRound(box.height())) +
                   (outside ? QString(", %1 far outside, drawn at the edge").arg(outside) : ""));
}

ZoneView::ZoneView(Editor& editor, Names& names, QWidget* parent) : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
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
    put_ = new QPushButton("Put an object here…");
    connect(put_, &QPushButton::clicked, this, [this] {
        const auto lot = pick(this, names_, "Objects", "id");
        if (!lot) return;
        PlaceDialog dialog(editor_, names_, *lot, this);
        dialog.choose_zone(number_);
        if (dialog.exec() == QDialog::Accepted) emit status_message(dialog.done());
    });
    auto* top = new QHBoxLayout;
    top->addWidget(search_, 1);
    own_ = new QPushButton("Make your own zone from it…");
    connect(own_, &QPushButton::clicked, this, &ZoneView::ask_own);
    top->addWidget(put_);
    top->addWidget(own_);
    layout->addWidget(about_);
    layout->addLayout(top);
    layout->addWidget(splitter, 1);
}

void ZoneView::show_zone(qlonglong zone) {
    const QString name = zone >= 0 && db_.is_open() ? db_.first("SELECT zoneName FROM ZoneTable WHERE zoneID=? LIMIT 1;", {zone}).toString() : QString();
    QString why;
    const QString res = res_folder(db_.path());
    number_ = zone;
    if (!zone_ || read_ != res + "|" + name || !zone_->still_so()) {
        zone_ = read_zone(res, name, &why);
        read_ = res + "|" + name;
    }
    tree_->clear();
    std::vector<QPointF> all;
    search_->setVisible(zone_.has_value());
    put_->setVisible(zone_.has_value());
    own_->setVisible(zone_.has_value());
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

void ZoneView::ask_own() {
    QDialog dialog(this);
    dialog.setWindowTitle("Your own zone");
    auto *name = new QLineEdit, *folder = new QLineEdit;
    auto* number = new QSpinBox;
    number->setRange(1, static_cast<int>(kLastZone));
    number->setValue(static_cast<int>(free_zone_number(db_)));
    auto* empty = new QCheckBox("Without people, enemies and things to smash");
    connect(name, &QLineEdit::textEdited, folder, [folder](const QString& text) { if (!folder->isModified()) folder->setText(folder_name(text)); });
    auto* hint = new QLabel(QString("A copy of %1 with all its files, below res/maps/mods. The original stays as it is. Then put objects into it, and lead a launch pad or a door to its number. "
                                    "A server needs the files and the rows too, and for enemies a navmesh under the new number.").arg(names_.name("ZoneTable", number_)));
    hint->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto check = [=] { buttons->button(QDialogButtonBox::Ok)->setEnabled(!name->text().trimmed().isEmpty() && !folder->text().isEmpty()); };
    connect(name, &QLineEdit::textChanged, &dialog, check);
    connect(folder, &QLineEdit::textChanged, &dialog, check);
    check();
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    auto* form = new QFormLayout(&dialog);
    form->addRow(hint);
    form->addRow("Name", name);
    form->addRow("Folder", folder);
    form->addRow("Number", number);
    form->addRow("", empty);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) return;
    const OwnZone zone{number_, number->value(), name->text(), folder->text(), empty->isChecked()};
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = editor_.run("Make zone " + zone.name, [&](Batch& b) { make_zone(b, res_folder(db_.path()), zone); });
    QApplication::restoreOverrideCursor();
    if (!ok) return;
    emit status_message(QString("%1 is zone %2.").arg(zone.name).arg(zone.number));
    emit open_record("ZoneTable", zone.number);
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

ObjectZonesView::ObjectZonesView(Editor& editor, Names& names, QWidget* parent) : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
    about_ = new QLabel;
    about_->setWordWrap(true);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Zone", "Places", "How", "Number"});
    tree_->setAlternatingRowColors(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c : {1, 2, 3}) tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    connect(tree_, &QTreeWidget::currentItemChanged, this, &ObjectZonesView::choose);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { if (!item->parent()) emit open_record("ZoneTable", item->data(3, Qt::DisplayRole).toLongLong()); });
    tree_->setExpandsOnDoubleClick(false);
    map_ = new ZoneMap;
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(tree_);
    splitter->addWidget(map_);
    splitter->setSizes({560, 500});
    put_ = new QPushButton("Put it into a zone…");
    move_ = new QPushButton("Move…");
    out_ = new QPushButton("Take out");
    connect(put_, &QPushButton::clicked, this, [this] { put(false); });
    connect(move_, &QPushButton::clicked, this, [this] { put(true); });
    connect(out_, &QPushButton::clicked, this, [this] { take_out(); });
    auto* buttons = new QHBoxLayout;
    for (auto* b : {put_, move_, out_}) buttons->addWidget(b);
    buttons->addStretch();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(about_);
    layout->addWidget(splitter, 1);
    layout->addLayout(buttons);
}

const Placement* ObjectZonesView::chosen() const {
    const auto* item = tree_->currentItem();
    if (!item || !item->parent()) return nullptr;
    const auto& zone = *places_[static_cast<size_t>(tree_->indexOfTopLevelItem(item->parent()))].entry.file;
    const Placement& p = zone.placements[item->data(0, Qt::UserRole).toUInt()];
    return p.id ? &p : nullptr;
}

void ObjectZonesView::put(bool move) {
    PlaceDialog dialog(editor_, names_, object_, this);
    const auto* item = tree_->currentItem();
    if (item) dialog.choose_zone((item->parent() ? item->parent() : item)->data(3, Qt::DisplayRole).toLongLong());
    if (move) {
        const Placement* p = chosen();
        if (!p || !dialog.move(p->id)) return;
    }
    if (dialog.exec() == QDialog::Accepted) emit status_message(dialog.done());
}

bool ObjectZonesView::take_out(bool ask) {
    const Placement* p = chosen();
    if (!p) return false;
    const Placement place = *p;  // the list is filled again meanwhile
    if (ask && QMessageBox::question(this, "Take out", QString("Take it out of %1?").arg(QFileInfo(place.file).fileName())) != QMessageBox::Yes) return false;
    const bool ok = editor_.run("Take out of a zone", [&](Batch& b) {
        const ClientMods client(QFileInfo(res_folder(db_.path())).absolutePath());
        b.put_file(client.place_of(place.file), drop_place(file_bytes(place.file), place.id));
    });
    if (ok) emit status_message(QString("Taken out of %1. The server needs the changed file too.").arg(QFileInfo(place.file).fileName()));
    return ok;
}

void ObjectZonesView::show_object(qlonglong object) {
    const auto* was = object == object_ ? tree_->currentItem() : nullptr;
    if (was && was->parent()) was = was->parent();
    const qlonglong zone = was ? was->data(3, Qt::DisplayRole).toLongLong() : -1;
    const bool open = was && was->isExpanded();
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
            for (size_t i = 0; i < p.entry.file->placements.size(); ++i) {
                const Placement& one = p.entry.file->placements[i];
                if (one.lot != object) continue;
                const QString where = one.way == Placement::Way::Network ? "network " + one.network : one.scene;
                auto* place = new QTreeWidgetItem(item, {QString("%1:  %2, %3, %4").arg(where).arg(one.x, 0, 'f', 1).arg(one.y, 0, 'f', 1).arg(one.z, 0, 'f', 1), {},
                                                         one.way == Placement::Way::Placed ? "placed" : one.way == Placement::Way::Spawner ? "spawner" : "spawner network"});
                place->setData(0, Qt::UserRole, static_cast<uint>(i));
                place->setToolTip(0, "x (to the left on the map), height, z (up on the map)");
            }
            if (p.entry.zone == zone) item->setExpanded(open);
            if (!again || p.entry.zone == zone) again = item;
        }
        if (again) tree_->setCurrentItem(again);
    }
    tree_->parentWidget()->setVisible(!places_.empty());
    put_->setEnabled(known && object >= 0);
    about_->setAlignment(places_.empty() ? Qt::AlignTop | Qt::AlignLeft : Qt::AlignVCenter | Qt::AlignLeft);
    about_->setText(res.isEmpty() ? QString("The client's res folder is not known: choose it in the Preview tab.")
                    : !known      ? QString("The client's folder has no zone files. They must be unpacked.")
                    : places_.empty() ? QString("It is in none of the %1 zones whose files the client has. A script, a skill or another object can still make it.").arg(known)
                                      : QString("From the files of %1 zones. Double-click opens the zone. Scripts, skills and other objects can make more of it.").arg(known));
    choose();
}

void ObjectZonesView::choose() {
    const auto* item = tree_->currentItem();
    const int row = item ? tree_->indexOfTopLevelItem(const_cast<QTreeWidgetItem*>(item->parent() ? item->parent() : item)) : -1;
    const int only = item && item->parent() ? item->data(0, Qt::UserRole).toInt() : -1;
    move_->setEnabled(chosen());
    out_->setEnabled(chosen());
    std::vector<QPointF> all, here;
    if (row >= 0 && row < static_cast<int>(places_.size()))
        for (int i = 0; const Placement& p : places_[static_cast<size_t>(row)].entry.file->placements) {
            all.emplace_back(p.x, p.z);
            if (only < 0 ? p.lot == object_ : i == only) here.emplace_back(p.x, p.z);
            ++i;
        }
    map_->show_places(std::move(all));
    map_->choose(std::move(here));
}

} // namespace resource_manager
