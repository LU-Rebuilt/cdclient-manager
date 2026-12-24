#include "npc_dialog.h"
#include "picker.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace resource_manager {

namespace {

QSpinBox* number(int from, int to, int value, const QString& tip = {}) {
    auto* s = new QSpinBox;
    s->setRange(from, to);
    s->setValue(value);
    s->setToolTip(tip);
    return s;
}

QDoubleSpinBox* factor(double value, const QString& tip) {
    auto* s = new QDoubleSpinBox;
    s->setRange(0, 100000);
    s->setDecimals(2);
    s->setSingleStep(0.1);
    s->setValue(value);
    s->setToolTip(tip);
    return s;
}

void choose(QComboBox* box, int color) {
    int at = box->findData(color);
    if (at < 0) {  // not in BrickColors: keep it all the same
        box->addItem(QString::number(color), color);
        at = box->count() - 1;
    }
    box->setCurrentIndex(at);
}

} // namespace

NpcDialog::NpcDialog(DbManager& db, Names& names, QWidget* parent) : QDialog(parent), db_(db), names_(names) {
    setWindowTitle("New NPC");
    resize(1000, 680);
    name_ = new QLineEdit;
    name_->setPlaceholderText("What players see");
    internal_ = new QLineEdit;
    internal_->setPlaceholderText("Same as the name");
    description_ = new QLineEdit;
    name_tag_ = new QCheckBox("Shows its name over its head");
    name_tag_->setChecked(true);
    auto* like = new QPushButton("Look like another NPC…");
    like->setToolTip("Takes over its looks and clothes, which can then be changed");
    connect(like, &QPushButton::clicked, this, [this] {
        if (const auto object = pick(this, names_, "Objects", "id")) look_like(*object);
    });
    auto* top = new QFormLayout;
    top->addRow("Name", name_);
    top->addRow("Internal name", internal_);
    top->addRow("Description", description_);
    top->addRow("", name_tag_);

    auto* pages = new QTabWidget;
    pages->addTab(looks_page(), "Looks");
    pages->addTab(role_page(), "Missions && shop");
    pages->addTab(fight_page(), "Health && skills");

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* make = buttons->addButton("Create", QDialogButtonBox::AcceptRole);
    make->setEnabled(false);
    connect(name_, &QLineEdit::textChanged, make, [make](const QString& t) { make->setEnabled(!t.trimmed().isEmpty()); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(like);
    auto* middle = new QHBoxLayout;
    middle->addWidget(pages, 1);
    preview_ = new PreviewView(db_);
    middle->addWidget(preview_, 1);
    layout->addLayout(middle, 1);
    // What it looks like, a moment after the last change
    auto* later = new QTimer(this);
    later->setSingleShot(true);
    later->setInterval(150);
    connect(later, &QTimer::timeout, this, [this] { preview_->show_minifig(plan()); });
    for (QSpinBox* s : {hairstyle_, chestdecal_, eyebrows_, eyes_, mouth_}) connect(s, &QSpinBox::valueChanged, later, qOverload<>(&QTimer::start));
    for (QComboBox* c : {chest_, legs_, haircolor_}) connect(c, &QComboBox::currentIndexChanged, later, qOverload<>(&QTimer::start));
    for (auto signal : {&QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved}) connect(wears_->model(), signal, later, qOverload<>(&QTimer::start));
    later->start();
    layout->addWidget(buttons);
}

QComboBox* NpcDialog::colors() const {
    auto* box = new QComboBox;
    box->setMaxVisibleItems(20);
    try {
        db_.query("SELECT id, red, green, blue, description FROM BrickColors ORDER BY id;", [&](sqlite3_stmt* s) {
            auto part = [&](int c) { return static_cast<float>(qBound(0.0, sqlite3_column_double(s, c), 1.0)); };
            QPixmap swatch(20, 14);
            swatch.fill(QColor::fromRgbF(part(1), part(2), part(3)));
            box->addItem(QIcon(swatch), QString("%1  %2").arg(sqlite3_column_int(s, 0)).arg(db_.text(s, 4)), sqlite3_column_int(s, 0));
        });
    } catch (const DbError&) {}
    if (!box->count()) box->addItem("0", 0);
    return box;
}

QWidget* NpcDialog::looks_page() {
    chest_ = colors();
    legs_ = colors();
    haircolor_ = colors();
    hairstyle_ = number(0, 13, 0, "0: none. A hat hides the hair. 11 to 13 are bald: the client has only 1 to 10");
    chestdecal_ = number(0, 100000, 0, "MinifigDecals_Torsos");
    eyebrows_ = number(0, 100000, 1, "MinifigDecals_Eyebrows");
    eyes_ = number(0, 100000, 1, "MinifigDecals_Eyes");
    mouth_ = number(0, 100000, 1, "MinifigDecals_Mouths");
    auto* form = new QFormLayout;
    form->addRow("Shirt color", chest_);
    form->addRow("Shirt print", chestdecal_);
    form->addRow("Leg color", legs_);
    form->addRow("Hair", hairstyle_);
    form->addRow("Hair color", haircolor_);
    form->addRow("Eyebrows", eyebrows_);
    form->addRow("Eyes", eyes_);
    form->addRow("Mouth", mouth_);
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addLayout(form);
    layout->addWidget(new QLabel("Wears and holds"));
    layout->addWidget(list_of(wears_, "Objects", "id", "item"), 1);
    return page;
}

QWidget* NpcDialog::role_page() {
    missions_ = new QTreeWidget;
    missions_->setHeaderLabels({"Mission", "Gives it", "Ends it"});
    missions_->setRootIsDecorated(false);
    missions_->header()->setStretchLastSection(false);
    missions_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    auto* add = new QPushButton("Add mission…");
    auto* remove = new QPushButton("Remove");
    connect(add, &QPushButton::clicked, this, [this] {
        const auto mission = pick(this, names_, "Missions", "id");
        if (!mission) return;
        for (int i = 0; i < missions_->topLevelItemCount(); ++i)
            if (missions_->topLevelItem(i)->data(0, Qt::UserRole).toLongLong() == *mission) return;
        auto* item = new QTreeWidgetItem(missions_, {QString("%1  %2").arg(*mission).arg(names_.name("Missions", *mission))});
        item->setData(0, Qt::UserRole, *mission);
        for (int c : {1, 2}) item->setCheckState(c, Qt::Checked);
    });
    connect(remove, &QPushButton::clicked, this, [this] { delete missions_->currentItem(); });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();

    shop_ = new QCheckBox("Has a shop");
    matrix_ = number(0, 1000000, 0, "What it sells: see Loot && Vendors");
    buy_ = factor(1, "Times the item's price");
    sell_ = factor(0.1, "Times the item's price, when players sell to it");
    refresh_ = number(0, 10000000, 1800, "Seconds until it has new stock");
    auto* shop = new QFormLayout;
    shop->addRow(shop_);
    matrix_->setSpecialValueText("a new list: fill it in the form");
    shop->addRow("Loot matrix", matrix_);
    shop->addRow("Price x", buy_);
    shop->addRow("Pays x", sell_);
    shop->addRow("New stock after s", refresh_);
    for (QWidget* w : std::initializer_list<QWidget*>{matrix_, buy_, sell_, refresh_}) {
        w->setEnabled(false);
        connect(shop_, &QCheckBox::toggled, w, &QWidget::setEnabled);
    }
    server_script_ = new QLineEdit;
    client_script_ = new QLineEdit;
    server_script_->setPlaceholderText("scripts\\…\\L_….lua, or empty");
    shop->addRow("Server script", server_script_);
    shop->addRow("Client script", client_script_);

    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(missions_, 1);
    layout->addLayout(buttons);
    auto* note = new QLabel("A mission that has no giver or end yet gets this NPC. One that has keeps it.");
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addLayout(shop);
    return page;
}

QWidget* NpcDialog::fight_page() {
    health_ = number(1, 100000000, 1);
    armor_ = factor(0, "");
    faction_ = number(-1, 100000, -1, "Factions. -1: nobody's enemy, as nearly all NPCs");
    smashable_ = new QCheckBox("Can be smashed");
    auto* form = new QFormLayout;
    form->addRow("Health", health_);
    form->addRow("Armor", armor_);
    form->addRow("Faction", faction_);
    form->addRow("", smashable_);
    auto* page = new QWidget;
    auto* layout = new QVBoxLayout(page);
    layout->addLayout(form);
    layout->addWidget(new QLabel("Skills"));
    layout->addWidget(list_of(skills_, "SkillBehavior", "skillID", "skill"), 1);
    return page;
}

void NpcDialog::add_item(QListWidget* list, const std::string& table, qlonglong key) {
    for (int i = 0; i < list->count(); ++i)
        if (list->item(i)->data(Qt::UserRole).toLongLong() == key) return;
    auto* item = new QListWidgetItem(QString("%1  %2").arg(key).arg(names_.name(table, key)), list);
    item->setData(Qt::UserRole, key);
}

QWidget* NpcDialog::list_of(QListWidget*& list, const std::string& table, const std::string& key, const QString& what) {
    list = new QListWidget;
    auto* add = new QPushButton("Add " + what + "…");
    auto* remove = new QPushButton("Remove");
    connect(add, &QPushButton::clicked, this, [this, l = list, table, key] {
        if (const auto chosen = pick(this, names_, table, key)) add_item(l, table, *chosen);
    });
    connect(remove, &QPushButton::clicked, this, [l = list] { delete l->currentItem(); });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();
    auto* box = new QWidget;
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(list);
    layout->addLayout(buttons);
    return box;
}

void NpcDialog::look_like(qlonglong object) {
    NpcPlan p;
    if (!copy_looks(db_, object, p)) return;
    choose(chest_, p.chest);
    choose(legs_, p.legs);
    choose(haircolor_, p.haircolor);
    hairstyle_->setValue(p.hairstyle);
    chestdecal_->setValue(p.chestdecal);
    eyebrows_->setValue(p.eyebrows);
    eyes_->setValue(p.eyes);
    mouth_->setValue(p.mouth);
    wears_->clear();
    for (qlonglong item : p.wears) add_item(wears_, "Objects", item);
}

NpcPlan NpcDialog::plan() const {
    NpcPlan p;
    p.name = name_->text().trimmed();
    p.internal_name = internal_->text().trimmed();
    p.description = description_->text().trimmed();
    p.name_tag = name_tag_->isChecked();
    p.chest = chest_->currentData().toInt();
    p.legs = legs_->currentData().toInt();
    p.haircolor = haircolor_->currentData().toInt();
    p.hairstyle = hairstyle_->value();
    p.chestdecal = chestdecal_->value();
    p.eyebrows = eyebrows_->value();
    p.eyes = eyes_->value();
    p.mouth = mouth_->value();
    for (int i = 0; i < wears_->count(); ++i) p.wears.push_back(wears_->item(i)->data(Qt::UserRole).toLongLong());
    p.health = health_->value();
    p.armor = armor_->value();
    p.faction = faction_->value();
    p.smashable = smashable_->isChecked();
    for (int i = 0; i < skills_->count(); ++i) p.skills.push_back(skills_->item(i)->data(Qt::UserRole).toLongLong());
    if (shop_->isChecked()) p.shop = NpcPlan::Shop{matrix_->value(), buy_->value(), sell_->value(), refresh_->value()};
    for (int i = 0; i < missions_->topLevelItemCount(); ++i) {
        const auto* item = missions_->topLevelItem(i);
        p.missions.push_back({item->data(0, Qt::UserRole).toLongLong(), item->checkState(1) == Qt::Checked, item->checkState(2) == Qt::Checked});
    }
    p.server_script = server_script_->text().trimmed();
    p.client_script = client_script_->text().trimmed();
    return p;
}

} // namespace resource_manager
