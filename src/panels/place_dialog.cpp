#include "place_dialog.h"
#include "core/client_files.h"
#include "core/client_mods.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace resource_manager {

PlaceDialog::PlaceDialog(Editor& editor, Names& names, qlonglong object, QWidget* parent)
    : QDialog(parent), editor_(editor), db_(editor.db()), names_(names), object_(object) {
    const QString name = names_.name("Objects", object);
    setWindowTitle(QString("Put %1 into a zone").arg(name.isEmpty() ? QString("object %1").arg(object) : name));
    zone_ = new QComboBox;
    files_ = zones_with_files(db_, res_folder(db_.path()));
    for (const auto& [zone, path] : files_) {
        const QString called = names_.name("ZoneTable", zone);
        zone_->addItem(QString("%1  %2").arg(zone).arg(called.isEmpty() ? QFileInfo(path).completeBaseName() : called));
    }
    zone_->setCurrentIndex(-1);
    map_ = new ZoneMap;
    map_->setMinimumSize(460, 420);
    map_->setCursor(Qt::CrossCursor);
    auto number = [](double low, double high, int decimals) {
        auto* box = new QDoubleSpinBox;
        box->setRange(low, high);
        box->setDecimals(decimals);
        return box;
    };
    x_ = number(-1e6, 1e6, 3);
    y_ = number(-1e6, 1e6, 3);
    z_ = number(-1e6, 1e6, 3);
    turn_ = number(-180, 180, 1);
    turn_->setWrapping(true);
    turn_->setSingleStep(15);
    turn_->setSuffix("°");
    turn_->setToolTip("Where its front points. 0 is up on the map, 90 to the left");
    scale_ = number(0.001, 1e5, 3);  // the game has things of size 300
    scale_->setValue(1);
    scale_->setSingleStep(0.1);
    spawner_ = new QCheckBox("Comes back when it was smashed or taken, after");
    spawner_->setToolTip("Then a spawner makes it, as in the game's own zones");
    spawner_->setChecked(comes_from_spawner());
    respawn_ = number(0, 86400, 1);
    respawn_->setValue(20);
    respawn_->setSuffix(" s");
    connect(spawner_, &QCheckBox::toggled, respawn_, &QWidget::setEnabled);
    respawn_->setEnabled(spawner_->isChecked());
    scene_ = new QComboBox;
    scene_->setToolTip("A zone is made of scenes; the game loads what is near the player. Chosen by the spot");
    on_ground_ = new QPushButton("On the ground");
    near_ = new QTreeWidget;
    near_->setHeaderLabels({"What is near", "Away", "Height"});
    near_->setRootIsDecorated(false);
    near_->header()->setStretchLastSection(false);
    near_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c : {1, 2}) near_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    near_->setToolTip("Double-click takes its height");
    connect(near_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { y_->setValue(item->data(2, Qt::UserRole).toDouble()); });
    about_ = new QLabel;
    about_->setWordWrap(true);

    auto* form = new QFormLayout;
    form->addRow("Zone", zone_);
    form->addRow("x (left)", x_);
    form->addRow("z (up)", z_);
    auto* height = new QHBoxLayout;
    height->addWidget(y_, 1);
    height->addWidget(on_ground_);
    form->addRow("Height", height);
    form->addRow("", near_);
    form->addRow("Direction", turn_);
    form->addRow("Size", scale_);
    auto* again = new QHBoxLayout;
    again->addWidget(spawner_);
    again->addWidget(respawn_);
    again->addStretch();
    form->addRow("", again);
    form->addRow("Scene", scene_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    save_ = buttons->addButton("Put it there", QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { if (save()) accept(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* right = new QVBoxLayout;
    right->addLayout(form, 1);
    right->addWidget(about_);
    right->addWidget(buttons);
    auto* layout = new QHBoxLayout(this);
    layout->addWidget(map_, 1);
    layout->addLayout(right);

    connect(zone_, &QComboBox::currentIndexChanged, this, &PlaceDialog::load);
    connect(map_, &ZoneMap::clicked, this, &PlaceDialog::choose_spot);
    connect(on_ground_, &QPushButton::clicked, this, [this] { if (const auto h = ground_ ? ground_->height(x_->value(), z_->value()) : std::nullopt) y_->setValue(*h); });
    for (auto* box : {x_, z_, turn_}) connect(box, &QDoubleSpinBox::valueChanged, this, &PlaceDialog::spot_changed);
    save_->setEnabled(false);
    about_->setText(files_.empty() ? "The client's folder has no zone files. They must be unpacked." : "Choose a zone, then click on the map. The wheel makes it larger, dragging moves it.");
}

bool PlaceDialog::comes_from_spawner() const {
    // Everything that can be smashed or taken, people, shops and quick builds
    return db_.first("SELECT COUNT(*) FROM ComponentsRegistry WHERE id=? AND component_type IN (7, 16, 17, 23, 48, 60, 73, 104);", {object_}).toInt() > 0;
}

bool PlaceDialog::choose_zone(qlonglong zone) {
    for (size_t i = 0; i < files_.size(); ++i)
        if (files_[i].first == zone) {
            zone_->setCurrentIndex(static_cast<int>(i));
            return true;
        }
    return false;
}

void PlaceDialog::load() {
    const int at = zone_->currentIndex();
    if (at < 0) return;
    const QString& path = files_[static_cast<size_t>(at)].second;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString why;
    try {
        scenes_ = read_scenes(path);
        ground_ = Ground::of(path);
    } catch (const DbError& e) {
        scenes_.clear();
        ground_.reset();
        why = QString::fromUtf8(e.what());
    }
    QApplication::restoreOverrideCursor();
    id_ = 0;
    std::vector<QPointF> all;
    {
        const QSignalBlocker block(scene_);
        scene_->clear();
        for (size_t i = 0; i < scenes_.size(); ++i) {
            for (const ScenePlace& p : scenes_[i].places) all.emplace_back(p.x, p.z);
            if (scenes_[i].plain && !scenes_[i].path.isEmpty()) scene_->addItem(scenes_[i].name, static_cast<uint>(i));
        }
    }
    map_->show_places(std::move(all));
    if (ground_) map_->show_ground(ground_->picture(), ground_->area());
    near_->clear();
    on_ground_->setEnabled(ground_ != nullptr);
    save_->setEnabled(false);
    about_->setText(!why.isEmpty() ? why : scene_->count() == 0 ? "None of its scenes can be read." : "Click on the map. The wheel makes it larger, dragging moves it.");
}

void PlaceDialog::choose_spot(QPointF spot) {
    if (scene_->count() == 0) return;
    filling_ = true;
    x_->setValue(spot.x());
    z_->setValue(spot.y());
    filling_ = false;
    spot_changed();
    const auto h = ground_ ? ground_->height(spot.x(), spot.y()) : std::nullopt;
    // Many zones have floors that are models. What stands close by knows better then
    const auto* next = near_->topLevelItem(0);
    if (h) y_->setValue(*h);
    else if (next) y_->setValue(next->data(2, Qt::UserRole).toDouble());
    if (id_) return;  // it stays in its scene
    const auto wanted = ground_ ? ground_->scene(spot.x(), spot.y()) : std::nullopt;
    for (int i = 0; i < scene_->count(); ++i)
        if (wanted ? scenes_[scene_->itemData(i).toUInt()].id == *wanted : i == 0) scene_->setCurrentIndex(i);
}

void PlaceDialog::spot_changed() {
    if (filling_ || scene_->count() == 0) return;
    const QPointF spot(x_->value(), z_->value());
    map_->mark(spot, turn_->value());
    struct Near { double away; const ScenePlace* place; };
    std::vector<Near> near;
    for (const Scene& s : scenes_)
        for (const ScenePlace& p : s.places)
            if (const double d = std::hypot(p.x - spot.x(), p.z - spot.y()); p.id != id_ && d < 60) near.push_back({d, &p});
    std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.away < b.away; });
    near_->clear();
    for (size_t i = 0; i < near.size() && i < 12; ++i) {
        const QString name = names_.name("Objects", near[i].place->lot);
        auto* item = new QTreeWidgetItem(near_, {name.isEmpty() ? QString("Object %1").arg(near[i].place->lot) : name, QString::number(near[i].away, 'f', 1), QString::number(near[i].place->y, 'f', 1)});
        item->setData(2, Qt::UserRole, near[i].place->y);
    }
    const auto h = ground_ ? ground_->height(spot.x(), spot.y()) : std::nullopt;
    about_->setText(h ? QString("The ground is at %1. If a floor, a bridge or a roof is above it, take the height of something that stands on it.").arg(*h, 0, 'f', 1)
                      : QString("There is no ground here. Take the height of something near."));
    save_->setEnabled(true);
}

bool PlaceDialog::move(quint64 id) {
    for (size_t i = 0; i < scenes_.size(); ++i)
        for (const ScenePlace& p : scenes_[i].places)
            if (p.id == id) {
                id_ = id;
                object_ = p.lot;
                if (scene_->findData(static_cast<uint>(i)) < 0) scene_->addItem(scenes_[i].name, static_cast<uint>(i));
                scene_->setCurrentIndex(scene_->findData(static_cast<uint>(i)));
                scene_->setEnabled(false);
                zone_->setEnabled(false);
                spawner_->setEnabled(false);
                save_->setText("Move it there");
                setWindowTitle(QString("Move %1").arg(names_.name("Objects", object_)));
                set_place(p);
                return true;
            }
    return false;
}

ScenePlace PlaceDialog::place() const {
    return {id_, object_, spawner_->isChecked(), respawn_->value(), x_->value(), y_->value(), z_->value(), turn_->value(), scale_->value()};
}

void PlaceDialog::set_place(const ScenePlace& p) {
    filling_ = true;
    x_->setValue(p.x);
    y_->setValue(p.y);
    z_->setValue(p.z);
    turn_->setValue(p.turn);
    scale_->setValue(p.scale);
    spawner_->setChecked(p.spawner);
    respawn_->setValue(p.respawn);
    respawn_->setEnabled(p.spawner);
    filling_ = false;
    spot_changed();
}

bool PlaceDialog::save() {
    if (scene_->currentIndex() < 0 || !save_->isEnabled()) return false;
    const Scene& scene = scenes_[scene_->currentData().toUInt()];
    std::set<quint64> taken;
    for (const Scene& s : scenes_) for (const ScenePlace& p : s.places) taken.insert(p.id);
    ScenePlace p = place();
    if (id_)  // the boxes round: what was not touched stays exactly
        for (const ScenePlace& was : scene.places)
            if (was.id == id_) {
                auto keep = [](double& now, double before, double step) { if (std::abs(now - before) <= step) now = before; };
                keep(p.x, was.x, 0.0006);
                keep(p.y, was.y, 0.0006);
                keep(p.z, was.z, 0.0006);
                keep(p.turn, was.turn, 0.06);
                keep(p.scale, was.scale, 0.0006);
                keep(p.respawn, was.respawn, 0.06);
            }
    const QString zone = names_.name("ZoneTable", files_[static_cast<size_t>(zone_->currentIndex())].first);
    const QString what = names_.name("Objects", object_);
    const bool ok = editor_.run(QString("%1 %2 in %3").arg(id_ ? "Move" : "Put", what, zone), [&](Batch& b) {
        const ClientMods client(QFileInfo(res_folder(db_.path())).absolutePath());
        b.put_file(client.place_of(scene.path), put_place(file_bytes(scene.path), p, taken));
    });
    if (ok) done_ = QString("%1 is in %2 now (%3). The server needs the changed file too.").arg(what, zone, QFileInfo(scene.path).fileName());
    return ok;
}

} // namespace resource_manager
