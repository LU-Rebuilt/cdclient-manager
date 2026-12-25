#include "record_panel.h"
#include "core/columns.h"
#include "core/client_files.h"
#include "core/goods.h"
#include "core/scripts.h"
#include "npc_dialog.h"
#include "picker.h"
#include "picture_dialog.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QScrollBar>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>

namespace resource_manager {

namespace {
// On every item: its table and row. On a value: its column. On a section: what a new row gets.
enum Role { TableRole = Qt::UserRole, RowRole, ColumnRole, RegistryRole, NewColumnRole, NewKeyRole, PhraseRole };

std::string equals(const std::string& column, qlonglong key) {
    return DbManager::quoted(column) + " = " + std::to_string(key);
}
} // namespace

const std::vector<RecordPanel::Kind>& RecordPanel::kinds() {
    static const std::vector<Kind> list = {
        {"Objects", "Objects", "id", {{"ObjectSkills", "objectTemplate", ""}, {"mapIcon", "LOT", ""}},
         {{"NpcIcons", "LOT", ""}, {"RewardCodes", "attachmentLOT", ""}, {"TamingBuildPuzzles", "NPCLot", ""}}},
        {"Missions", "Missions", "id", {{"MissionText", "id", ""}, {"MissionTasks", "id", "uid"}},
         {{"MissionNPCComponent", "missionID", ""}, {"MissionEmail", "missionID", "ID"}}},
        {"Skills", "SkillBehavior", "skillID", {}, {{"ObjectSkills", "skillID", ""}, {"ItemSetSkills", "SkillID", ""}}},
        {"Behaviors", "BehaviorTemplate", "behaviorID", {{"BehaviorParameter", "behaviorID", ""}}, {}},
        {"Activities", "Activities", "ActivityID", {{"ActivityRewards", "objectTemplate", ""}, {"ActivityText", "activityID", ""}},
         {{"RebuildComponent", "activityID", ""}}},
        {"Zones", "ZoneTable", "zoneID", {{"ZoneSummary", "zoneID", "_uniqueID"}, {"ZoneLoadingTips", "zoneid", "id"}},
         {{"PropertyTemplate", "mapID", ""}, {"Activities", "instanceMapID", ""}, {"PropertyEntranceComponent", "mapID", ""}}},
        {"Properties", "PropertyTemplate", "id", {}, {}},
        {"Item sets", "ItemSets", "setID", {}, {}},
        {"Buffs", "BuffDefinitions", "ID", {{"BuffParameters", "BuffID", ""}}, {}},
        {"Effects", "BehaviorEffect", "effectID", {}, {{"BehaviorTemplate", "effectID", ""}}},
        {"Preconditions", "Preconditions", "id", {}, {}},
    };
    return list;
}

RecordPanel::RecordPanel(Editor& editor, Names& names, QWidget* parent)
    : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
    kind_box_ = new QComboBox;
    for (const Kind& k : kinds()) kind_box_->addItem(k.title);
    connect(kind_box_, &QComboBox::currentIndexChanged, this, [this] {
        key_ = -1;
        fill_list();
        show_current();
    });
    search_ = new QLineEdit;
    search_->setPlaceholderText("Name or number…");
    search_->setClearButtonEnabled(true);
    connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) {
        for (int i = 0; i < list_->count(); ++i)
            list_->item(i)->setHidden(!list_->item(i)->text().contains(text, Qt::CaseInsensitive));
    });
    list_ = new QListWidget;
    list_->setUniformItemSizes(true);
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) {
        if (filling_ || !item) return;
        key_ = item->data(Qt::UserRole).toLongLong();
        show_current();
    });

    title_ = new QLabel("Choose something on the left");
    title_->setStyleSheet("font-weight:bold; font-size:14px;");
    title_->setWordWrap(true);
    tree_ = new QTreeWidget;
    tree_->setObjectName("columns");
    tree_->setHeaderLabels({"Column", "Value", "Meaning", "What it does"});
    tree_->setColumnWidth(0, 240);
    tree_->setColumnWidth(1, 200);
    tree_->setColumnWidth(2, 200);
    tree_->setAlternatingRowColors(true);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (column == 1 && (item->flags() & Qt::ItemIsEditable)) tree_->editItem(item, 1);
    });
    connect(tree_, &QTreeWidget::itemChanged, this, &RecordPanel::item_edited);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &RecordPanel::context_menu);

    form_ = new FormPanel(editor_, names_);
    connect(form_, &FormPanel::open_record, this, &RecordPanel::open);
    connect(form_, &FormPanel::try_loot, this, &RecordPanel::try_loot);
    connect(form_, &FormPanel::separate_component, this, [this](int64_t registry) { separate_component(registry); });
    views_ = new QTabWidget;
    beside_form_ = new PreviewView(db_);
    form_page_ = new QSplitter(Qt::Horizontal);
    form_page_->addWidget(form_);
    form_page_->addWidget(beside_form_);
    form_page_->setSizes({640, 360});
    form_page_->setStretchFactor(0, 1);
    views_->addTab(form_page_, "Form");
    views_->addTab(tree_, "All columns");
    sources_ = new SourcesView(db_, names_);
    chain_ = new ChainView(db_, names_);
    views_->addTab(sources_, "Where from");
    views_->addTab(chain_, "Chain");
    preview_ = new PreviewView(db_);
    preview_->add_textures(editor_);
    views_->addTab(preview_, "Preview");
    zone_ = new ZoneView(editor_, names_);
    views_->addTab(zone_, "What is there");
    animations_ = new AnimationsView(editor_, names_);
    views_->addTab(animations_, "Animations");
    stands_ = new ObjectZonesView(editor_, names_);
    connect(stands_, &ObjectZonesView::status_message, this, &RecordPanel::status_message);
    connect(zone_, &ZoneView::status_message, this, &RecordPanel::status_message);
    views_->addTab(stands_, "Where it stands");
    uses_ = new UsesView(db_, names_);
    views_->addTab(uses_, "Used by");
    connect(uses_, &UsesView::open_record, this, &RecordPanel::open);
    connect(uses_, &UsesView::go_to_row, this, &RecordPanel::go_to_row);
    connect(stands_, &ObjectZonesView::open_record, this, &RecordPanel::open);
    connect(zone_, &ZoneView::open_record, this, &RecordPanel::open);
    connect(sources_, &SourcesView::open_record, this, &RecordPanel::open);
    connect(chain_, &ChainView::open_record, this, &RecordPanel::open);
    connect(views_, &QTabWidget::tabBarClicked, this, [this](int i) { if (i >= 0) view_ = i; });
    connect(views_, &QTabWidget::currentChanged, this, &RecordPanel::fill_view);
    language_ = new QComboBox;
    language_->setToolTip("Language of the game text");
    language_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    connect(language_, &QComboBox::activated, this, [this](int i) {
        names_.set_language(language_->itemText(i));
        fill_list();
        show_current();
    });

    new_npc_ = new QPushButton("New NPC…");
    connect(new_npc_, &QPushButton::clicked, this, &RecordPanel::ask_npc);
    script_ = new QPushButton("Script");
    script_->setMenu(new QMenu(script_));
    connect(script_->menu(), &QMenu::aboutToShow, this, [this] { fill_script_menu(script_->menu()); });
    duplicate_ = new QPushButton("Duplicate…");
    add_component_ = new QPushButton("Add component…");
    delete_ = new QPushButton("Delete");
    connect(duplicate_, &QPushButton::clicked, this, &RecordPanel::ask_duplicate);
    connect(add_component_, &QPushButton::clicked, this, &RecordPanel::ask_component);
    connect(delete_, &QPushButton::clicked, this, &RecordPanel::remove_record);

    auto* left = new QWidget;
    auto* left_layout = new QVBoxLayout(left);
    left_layout->setContentsMargins(0, 0, 0, 0);
    left_layout->addWidget(kind_box_);
    left_layout->addWidget(search_);
    left_layout->addWidget(list_);
    auto* right = new QWidget;
    auto* right_layout = new QVBoxLayout(right);
    right_layout->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    top->addWidget(title_, 1);
    top->addWidget(language_);
    top->addWidget(new_npc_);
    top->addWidget(script_);
    top->addWidget(add_component_);
    top->addWidget(duplicate_);
    top->addWidget(delete_);
    right_layout->addLayout(top);
    right_layout->addWidget(views_);
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({330, 1000});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter);

    // Any tab, or an undo, may have changed what is shown. Later, because the tree may still be
    // finishing the edit itself.
    auto* refresh = new QTimer(this);
    refresh->setSingleShot(true);
    connect(refresh, &QTimer::timeout, this, [this] {
        if (list_->property("stale").toBool()) fill_list();
        show_current();
    });
    connect(&editor_, &Editor::changed, this, [this, refresh](const std::vector<Change>& changes) {
        if (std::any_of(changes.begin(), changes.end(), [](const Change& c) { return c.kind == Change::Kind::File; }))
            for (PreviewView* p : {preview_, beside_form_, animations_->preview()}) p->files_changed();
        for (const Change& c : changes)
            if (c.table == kind().table || (c.kind == Change::Kind::Text && c.table.starts_with(std::string(kind().table) + "_")))
                list_->setProperty("stale", true);
        refresh->start();
    });
    show_current();
}

void RecordPanel::reload_languages() {
    language_->clear();
    language_->addItems(names_.locale().languages());
    const int at = language_->findText(names_.language());
    language_->setCurrentIndex(std::max(at, 0));
    names_.set_language(language_->currentText());
    language_->setVisible(language_->count() > 0);
}

void RecordPanel::reload() {
    reload_languages();
    key_ = -1;
    fill_list();
    show_current();
}

void RecordPanel::fill_list() {
    filling_ = true;
    list_->setProperty("stale", false);
    list_->clear();
    const Kind& k = kind();
    if (db_.is_open() && db_.has_table(k.table)) {
        for (const auto& [key, name] : names_.all(k.table, k.key)) {
            auto* item = new QListWidgetItem(QString("%1  %2").arg(key).arg(name.simplified()), list_);
            item->setData(Qt::UserRole, key);
            item->setHidden(!item->text().contains(search_->text(), Qt::CaseInsensitive));
            if (key == key_) list_->setCurrentItem(item);
        }
    }
    filling_ = false;
}

bool RecordPanel::shows(const std::string& table) {
    return std::any_of(kinds().begin(), kinds().end(), [&](const Kind& k) { return table == k.table; });
}

void RecordPanel::open(const std::string& table, qlonglong key) {
    if (shows(table)) return show_record(table, key);
    for (const Relation& r : relations())
        if (table == r.parent) {
            const QVariant row = db_.first("SELECT rowid FROM " + DbManager::quoted(table) + " WHERE " + DbManager::quoted(r.parent_column) + "=? LIMIT 1;", {key});
            if (row.isValid()) emit go_to_row(table, row.toLongLong());
            return;
        }
}

void RecordPanel::show_record(const std::string& kind_table, qlonglong key) {
    for (size_t i = 0; i < kinds().size(); ++i)
        if (kind_table == kinds()[i].table) kind_box_->setCurrentIndex(static_cast<int>(i));
    if (kind_table != kind().table) return;
    search_->clear();
    key_ = key;
    for (int i = 0; i < list_->count(); ++i)
        if (list_->item(i)->data(Qt::UserRole).toLongLong() == key) {
            list_->setCurrentRow(i);
            list_->scrollToItem(list_->item(i));
        }
    show_current();
}

int RecordPanel::component_users(int type, qlonglong component_id) const {
    // Types that share a table share its rows too.
    const ComponentType* c = component_type(type);
    std::string types;
    for (const ComponentType& other : component_types())
        if (c && *c->table && std::string(other.table) == c->table) types += (types.empty() ? "" : ",") + std::to_string(other.type);
    if (types.empty()) return 0;
    return db_.first("SELECT COUNT(DISTINCT id) FROM ComponentsRegistry WHERE component_id=? AND component_type IN (" + types + ");",
                     {component_id}).toInt();
}

void RecordPanel::add_section(const QString& title, const std::string& table, const std::string& where,
                              const RowValues& new_row, int64_t registry_rowid) {
    if (!db_.has_table(table)) return;
    const QString table_name = QString::fromStdString(table);
    auto* section = new QTreeWidgetItem(tree_, {title});
    if (const TableHelp* help = help_of(table)) section->setToolTip(0, help->about);
    section->setData(0, TableRole, table_name);
    section->setData(0, RegistryRole, static_cast<qlonglong>(registry_rowid));
    if (!new_row.empty()) {
        section->setData(0, NewColumnRole, QString::fromStdString(new_row.front().first));
        section->setData(0, NewKeyRole, new_row.front().second);
    }
    QFont bold = section->font(0);
    bold.setBold(true);
    section->setFont(0, bold);

    std::vector<std::pair<int64_t, RowValues>> rows;
    try {
        const auto columns = db_.column_names(table);
        db_.query("SELECT rowid, * FROM " + DbManager::quoted(table) + " WHERE " + where + " LIMIT 200;", [&](sqlite3_stmt* s) {
            RowValues row;
            for (size_t i = 0; i < columns.size(); ++i) row.emplace_back(columns[i], db_.value(s, static_cast<int>(i) + 1));
            rows.emplace_back(sqlite3_column_int64(s, 0), std::move(row));
        });
    } catch (const DbError&) {  // a version without that column
        delete section;
        return;
    }
    if (rows.empty()) section->setText(1, "no rows");
    if (rows.size() == 200) section->setText(1, "the first 200 rows");
    section->setFirstColumnSpanned(section->text(1).isEmpty());  // the title is longer than any column
    for (const auto& [rowid, values] : rows) {
        QTreeWidgetItem* parent = section;
        if (rows.size() > 1) {
            parent = new QTreeWidgetItem(section, {QString("Row %1").arg(section->childCount() + 1)});
            // A short hint of what the row is
            for (const auto& [column, value] : values) {
                const QString meaning = names_.meaning(table, column, value);
                if (!meaning.isEmpty() && !where.starts_with(DbManager::quoted(column))) { parent->setText(2, meaning); break; }
            }
        }
        for (auto* item : {section, parent}) {
            item->setData(0, TableRole, table_name);
            item->setData(0, RowRole, rows.size() > 1 && item == section ? QVariant() : QVariant(static_cast<qlonglong>(rowid)));
        }
        for (const auto& [column, value] : values) {
            QString meaning = names_.meaning(table, column, value);
            if (meaning.isEmpty()) meaning = value_meaning(table, column, value);
            const ColumnHelp* help = help_of(table, column);
            auto* item = new QTreeWidgetItem(parent, {QString::fromStdString(column), DbManager::display(value), meaning, help ? about_text(*help) : QString()});
            const QString tip = help_text(table, column);
            for (int c : {0, 3}) item->setToolTip(c, tip);
            item->setToolTip(2, meaning);
            item->setData(0, TableRole, table_name);
            item->setData(0, RowRole, static_cast<qlonglong>(rowid));
            item->setData(0, ColumnRole, QString::fromStdString(column));
            if (value.typeId() != QMetaType::QByteArray) item->setFlags(item->flags() | Qt::ItemIsEditable);
            if (!value.isValid()) {
                item->setForeground(0, Qt::gray);
                item->setToolTip(1, "NULL");
            }
        }
    }
    section->setExpanded(true);
}

// The rows whose game text belongs to the open record.
std::vector<std::pair<std::string, qlonglong>> RecordPanel::texts_of() const {
    const Kind& k = kind();
    std::vector<std::pair<std::string, qlonglong>> texts{{k.table, key_}};
    for (const Link& l : k.owned) {
        if (!db_.has_table(l.table)) continue;
        if (!*l.unique_column) texts.emplace_back(l.table, key_);
        else db_.query("SELECT " + DbManager::quoted(l.unique_column) + " FROM " + DbManager::quoted(l.table) + " WHERE " + equals(l.column, key_) + ";",
                       [&](sqlite3_stmt* s) { texts.emplace_back(l.table, sqlite3_column_int64(s, 0)); });
    }
    return texts;
}

// The game text of rows, by table and key.
void RecordPanel::add_texts(const std::vector<std::pair<std::string, qlonglong>>& rows) {
    if (!names_.locale().is_loaded()) return;
    auto* section = new QTreeWidgetItem(tree_, {"Game text (" + language_->currentText() + ")"});
    QFont bold = section->font(0);
    bold.setBold(true);
    section->setFont(0, bold);
    for (const auto& [table, key] : rows)
        for (const PhraseKind& k : phrase_kinds()) {
            if (table != k.table) continue;
            const QString id = phrase_id(k, key), text = names_.phrase(id);
            auto* item = new QTreeWidgetItem(section, {id, text});
            item->setData(0, PhraseRole, id);
            item->setFlags(item->flags() | Qt::ItemIsEditable);
            item->setToolTip(1, text);
            if (text.isNull()) item->setForeground(0, Qt::gray);
        }
    section->setExpanded(true);
    if (section->childCount() == 0) delete section;
}

void RecordPanel::show_current() {
    // A form for missions and items, all columns for the rest
    const bool has_form = form_->can_show(kind().table, key_);
    if (has_form) form_->show_record(kind().table, key_);
    else form_->clear();
    {
        const QSignalBlocker block(views_);
        const std::string table = kind().table;
        const bool open_one = db_.is_open() && key_ >= 0;
        views_->setTabVisible(0, has_form);
        views_->setTabVisible(2, open_one && table == "Objects");
        views_->setTabVisible(3, open_one && table == "Missions");
        views_->setTabVisible(4, open_one && table == "Objects");
        views_->setTabVisible(5, open_one && table == "ZoneTable");
        views_->setTabVisible(7, open_one && table == "Objects");
        views_->setTabVisible(8, open_one);
        views_->setTabVisible(6, open_one && table == "Objects" && !animation_groups(db_, key_).empty());
        views_->setCurrentIndex(views_->isTabVisible(view_) ? view_ : has_form ? 0 : 1);
    }
    fill_view();

    // Keep what is open and where the view is.
    QSet<QString> closed;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (!tree_->topLevelItem(i)->isExpanded()) closed.insert(tree_->topLevelItem(i)->text(0));
    const int scroll = tree_->verticalScrollBar()->value();

    filling_ = true;
    tree_->clear();
    const Kind& k = kind();
    const bool objects = std::string(k.table) == "Objects";
    const bool open = db_.is_open() && key_ >= 0;
    add_component_->setVisible(objects);
    new_npc_->setVisible(objects);
    script_->setVisible(open && (objects || (std::string(k.table) == "ZoneTable" && scripts_of_zone(db_, key_).row)));
    new_npc_->setEnabled(db_.is_open());
    for (auto* b : {duplicate_, add_component_, delete_}) b->setEnabled(open);
    if (!open) {
        title_->setText("Choose something on the left");
        filling_ = false;
        return;
    }
    title_->setText(QString("%1  %2").arg(key_).arg(names_.name(k.table, key_)));
    const QVariant key(key_);
    add_section(k.table, k.table, equals(k.key, key_), {{k.key, key}});
    if (objects) {
        struct Entry { int64_t rowid; int type; QVariant id; };
        std::vector<Entry> entries;
        db_.query("SELECT rowid, component_type, component_id FROM ComponentsRegistry WHERE id=? ORDER BY component_type;",
                  [&](sqlite3_stmt* s) { entries.push_back({sqlite3_column_int64(s, 0), sqlite3_column_int(s, 1), db_.value(s, 2)}); }, {key});
        for (const Entry& e : entries) {
            const ComponentType* c = component_type(e.type);
            QString title = QString("%1 (component %2)").arg(c ? QString(c->name) : "Unknown").arg(e.type);
            if (c && *c->table && e.id.toLongLong() > 0) {
                const int users = component_users(e.type, e.id.toLongLong());
                title += QString(": %1 %2").arg(c->table).arg(e.id.toLongLong());
                if (users > 1) title += QString(", shared by %1 objects").arg(users);
                add_section(title, c->table, equals(c->key, e.id.toLongLong()), {{c->key, e.id}}, e.rowid);
            } else {
                add_section(title, "ComponentsRegistry", "rowid = " + std::to_string(e.rowid), {}, e.rowid);
            }
        }
    }
    for (const Link& l : k.owned) add_section(l.table, l.table, equals(l.column, key_), {{l.column, key}});
    if (std::string(k.table) == "ItemSets")
        add_section("ItemSetSkills", "ItemSetSkills",
                    "SkillSetID IN (SELECT v FROM (SELECT skillSetWith2 v FROM ItemSets WHERE setID=" + std::to_string(key_) +
                    " UNION SELECT skillSetWith3 FROM ItemSets WHERE setID=" + std::to_string(key_) +
                    " UNION SELECT skillSetWith4 FROM ItemSets WHERE setID=" + std::to_string(key_) +
                    " UNION SELECT skillSetWith5 FROM ItemSets WHERE setID=" + std::to_string(key_) +
                    " UNION SELECT skillSetWith6 FROM ItemSets WHERE setID=" + std::to_string(key_) + "))", {});
    for (const Link& l : k.related) add_section(QString("Used in %1").arg(l.table), l.table, equals(l.column, key_), {{l.column, key}});
    add_texts(texts_of());
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (closed.contains(tree_->topLevelItem(i)->text(0))) tree_->topLevelItem(i)->setExpanded(false);
    tree_->verticalScrollBar()->setValue(scroll);
    filling_ = false;
}

bool RecordPanel::add_npc(const NpcPlan& plan) {
    qlonglong made = -1;
    if (!editor_.run("New NPC " + plan.name, [&](Batch& b) { made = create_npc(b, plan); })) return false;
    fill_list();
    show_record("Objects", made);
    emit status_message(QString("Made object %1. Place it in a zone with the zone tools.").arg(made));
    return true;
}

void RecordPanel::ask_npc() {
    NpcDialog dialog(db_, names_, this);
    dialog.look_like(key_);  // the open one, if it is a minifig
    while (dialog.exec() == QDialog::Accepted)
        if (add_npc(dialog.plan())) return;  // else it stays, with what was typed
}

void RecordPanel::fill_script_menu(QMenu* menu) {
    menu->clear();
    const bool object = std::string(kind().table) == "Objects";
    const ObjectScripts has = object ? scripts_of(db_, key_) : scripts_of_zone(db_, key_);
    const QString res = res_folder(db_.path());
    for (const bool server : {false, true}) {
        const QString path = server ? has.server : has.client;
        if (path.isEmpty()) continue;
        const bool there = !client_file(res, path).isEmpty();
        auto* action = menu->addAction(QString("Edit %1: %2%3").arg(server ? "script of the server" : "script", QString(path).replace('\\', '/').section('/', -1), there ? "" : "  (the client does not have it)"),
                                       this, [this, path] { emit edit_script(path); });
        action->setEnabled(there);
    }
    if (object) menu->addAction("New script…", this, [this] { emit new_script(key_); });
}

void RecordPanel::fill_view() {
    if (views_->currentWidget() == sources_) sources_->show_item(key_);
    if (views_->currentWidget() == preview_) preview_->show_object(key_);
    if (views_->currentWidget() == form_page_) {
        const std::string table = kind().table;
        beside_form_->setVisible(table == "Objects" || table == "ItemSets");
        if (table == "Objects") beside_form_->show_object(key_);
        if (table == "ItemSets") {
            MinifigLook look;
            look.wears = form_->outfit();
            beside_form_->show_minifig(look);
        }
    }
    if (views_->currentWidget() == uses_) uses_->show_thing(kind().table, key_);
    if (views_->currentWidget() == chain_) chain_->show_mission(key_);
    if (views_->currentWidget() == zone_) zone_->show_zone(key_);
    if (views_->currentWidget() == stands_) stands_->show_object(key_);
    if (views_->currentWidget() == animations_) animations_->show_object(key_);
}

void RecordPanel::item_edited(QTreeWidgetItem* item, int column) {
    if (filling_ || column != 1) return;
    if (const QString phrase = item->data(0, PhraseRole).toString(); !phrase.isEmpty()) {
        const QString text = item->text(1);
        if (text != names_.phrase(phrase)) editor_.set_text(phrase, names_.language(), text.isEmpty() ? QString() : text);
        return;
    }
    const std::string table = item->data(0, TableRole).toString().toStdString();
    const std::string name = item->data(0, ColumnRole).toString().toStdString();
    const int64_t rowid = item->data(0, RowRole).toLongLong();
    try {
        const QVariant now = db_.first("SELECT " + DbManager::quoted(name) + " FROM " + DbManager::quoted(table) + " WHERE rowid=?;",
                                       {static_cast<qlonglong>(rowid)});
        if (item->text(1) == DbManager::display(now)) return;  // left as it was
        for (const ColumnInfo& c : db_.columns(table))
            if (c.name == name && editor_.set(table, rowid, name, DbManager::from_text(c, item->text(1)))) return;
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
    }
    QTimer::singleShot(0, this, &RecordPanel::show_current);  // show what is stored
}

void RecordPanel::context_menu(const QPoint& pos) {
    auto* item = tree_->itemAt(pos);
    if (!item) return;
    auto* section = item;
    while (section->parent()) section = section->parent();
    const std::string table = item->data(0, TableRole).toString().toStdString();
    const QVariant row = item->data(0, RowRole);
    const std::string column = item->data(0, ColumnRole).toString().toStdString();
    const int64_t rowid = row.toLongLong();

    QMenu menu;
    if (!column.empty()) {
        const QVariant value = db_.first("SELECT " + DbManager::quoted(column) + " FROM " + DbManager::quoted(table) + " WHERE rowid=?;", {row});
        if (const Relation* r = relation_of(table, column)) {
            const std::string parent = r->parent, parent_column = r->parent_column;
            menu.addAction(QString("Choose from %1…").arg(r->parent), this, [this, table, rowid, column, parent, parent_column, value] {
                if (const auto key = pick(this, names_, parent, parent_column, value.toLongLong())) editor_.set(table, rowid, column, *key);
            });
            bool record = false;
            for (const Kind& k : kinds()) record |= parent == k.table;
            const QVariant at = db_.first("SELECT rowid FROM " + DbManager::quoted(parent) + " WHERE " +
                                          DbManager::quoted(r->parent_column) + "=? LIMIT 1;", {value});
            auto* go = menu.addAction(QString("Open %1 %2").arg(r->parent, value.toString()), this, [this, parent, value, record, at] {
                if (record) show_record(parent, value.toLongLong());
                else emit go_to_row(parent, at.toLongLong());
            });
            go->setEnabled(at.isValid());
        }
        if (names_icon(table, column)) {
            menu.addAction("New picture…", this, [this, table, rowid, column] { ask_new_icon(this, editor_, table, rowid, column); });
            menu.addAction("Save as PNG…", this, [this, table, rowid, column] { save_icon(this, editor_, table, rowid, column); });
        }
        menu.addAction("Set to NULL", this, [this, table, rowid, column] { editor_.set(table, rowid, column, {}); })->setEnabled(value.isValid());
        menu.addSeparator();
    }
    if (row.isValid()) {
        menu.addAction("Show in the table", this, [this, table, rowid] { emit go_to_row(table, rowid); });
        menu.addAction("Duplicate row", this, [this, table, rowid] {
            editor_.run("Duplicate in " + QString::fromStdString(table), [&](Batch& b) { b.duplicate(table, rowid); });
        });
        menu.addAction("Delete row", this, [this, table, rowid] { editor_.remove(table, {rowid}); });
    }
    const QString new_column = section->data(0, NewColumnRole).toString();
    if (!new_column.isEmpty()) {
        const std::string section_table = section->data(0, TableRole).toString().toStdString();
        const QVariant key = section->data(0, NewKeyRole);
        menu.addAction("Add row", this, [this, section_table, new_column, key] {
            editor_.insert(section_table, {{new_column.toStdString(), key}});
        });
    }
    if (const int64_t registry = section->data(0, RegistryRole).toLongLong(); registry > 0) {
        menu.addSeparator();
        if (section->text(0).contains(", shared by "))
            menu.addAction("Give this object its own copy", this, [this, registry] { separate_component(registry); });
        menu.addAction("Remove component", this, [this, registry] { editor_.remove("ComponentsRegistry", {registry}); })
            ->setToolTip("The component's own row stays");
    }
    menu.exec(tree_->viewport()->mapToGlobal(pos));
}

// Rowids of `table` where column = key.
static std::vector<int64_t> rowids(DbManager& db, const std::string& table, const std::string& column, const QVariant& key) {
    std::vector<int64_t> out;
    if (db.has_table(table))
        db.query("SELECT rowid FROM " + DbManager::quoted(table) + " WHERE " + DbManager::quoted(column) + "=?;",
                 [&](sqlite3_stmt* s) { out.push_back(sqlite3_column_int64(s, 0)); }, {key});
    return out;
}

static qlonglong next_number(DbManager& db, const std::string& table, const std::string& column) {
    return db.first("SELECT COALESCE(MAX(" + DbManager::quoted(column) + "),0)+1 FROM " + DbManager::quoted(table) + ";").toLongLong();
}

// Copies the rows of a component and gives them the next free number, which is returned.
static qlonglong copy_component(Batch& b, const ComponentType& c, const QVariant& component_id) {
    const qlonglong id = next_number(b.db, c.table, c.key);
    for (int64_t r : rowids(b.db, c.table, c.key, component_id)) b.duplicate(c.table, r, {{c.key, id}});
    return id;
}

qlonglong RecordPanel::free_key() const { return free_number(db_, kind().table, kind().key); }

bool RecordPanel::duplicate(qlonglong new_key, bool own_components) {
    const Kind& k = kind();
    const QVariant old(key_), key(new_key);
    if (!rowids(db_, k.table, k.key, key).empty()) {
        emit editor_.failed(QString("%1 %2 is already in use.").arg(k.title).arg(new_key));
        return false;
    }
    const bool ok = editor_.run(QString("Duplicate %1 %2").arg(k.table).arg(key_), [&](Batch& b) {
        for (int64_t r : rowids(db_, k.table, k.key, old)) b.duplicate(k.table, r, {{k.key, key}});
        b.copy_texts(k.table, key_, new_key);
        for (const Link& l : k.owned)
            for (int64_t r : rowids(db_, l.table, l.column, old)) {
                RowValues with{{l.column, key}};
                if (*l.unique_column) {
                    const qlonglong was = db_.first("SELECT " + DbManager::quoted(l.unique_column) + " FROM " + DbManager::quoted(l.table) + " WHERE rowid=?;",
                                                    {static_cast<qlonglong>(r)}).toLongLong();
                    const qlonglong is = next_number(db_, l.table, l.unique_column);
                    with.emplace_back(l.unique_column, is);
                    b.copy_texts(l.table, was, is);
                }
                b.duplicate(l.table, r, with);
            }
        for (const Link& l : k.owned)
            if (!*l.unique_column) b.copy_texts(l.table, key_, new_key);
        if (std::string(k.table) != "Objects") return;
        for (int64_t r : rowids(db_, "ComponentsRegistry", "id", old)) {
            RowValues with{{"id", key}};
            const RowValues entry = db_.row("ComponentsRegistry", r);
            int type = 0;
            QVariant component;
            for (const auto& [name, value] : entry) {
                if (name == "component_type") type = value.toInt();
                if (name == "component_id") component = value;
            }
            const ComponentType* c = component_type(type);
            if (own_components && c && *c->table && component.toLongLong() > 0 &&
                !rowids(db_, c->table, c->key, component).empty())
                with.emplace_back("component_id", copy_component(b, *c, component));
            b.duplicate("ComponentsRegistry", r, with);
        }
    });
    if (ok) show_record(k.table, new_key);
    return ok;
}

bool RecordPanel::add_component(int type) {
    const ComponentType* c = component_type(type);
    return editor_.run(QString("Add component %1").arg(type), [&](Batch& b) {
        qlonglong id = 0;
        if (c && *c->table) {
            id = next_number(db_, c->table, c->key);
            b.insert(c->table, {{c->key, id}});
        }
        b.insert("ComponentsRegistry", {{"id", key_}, {"component_type", type}, {"component_id", id}});
    });
}

bool RecordPanel::separate_component(int64_t registry_rowid) {
    return editor_.run("Own copy of a component", [&](Batch& b) {
        int type = 0;
        QVariant component;
        for (const auto& [name, value] : db_.row("ComponentsRegistry", registry_rowid)) {
            if (name == "component_type") type = value.toInt();
            if (name == "component_id") component = value;
        }
        const ComponentType* c = component_type(type);
        if (!c || !*c->table) throw DbError("This component has no row of its own.");
        b.set("ComponentsRegistry", registry_rowid, "component_id", copy_component(b, *c, component));
    });
}

void RecordPanel::ask_duplicate() {
    QDialog dialog(this);
    dialog.setWindowTitle("Duplicate");
    auto* number = new QSpinBox;
    number->setRange(1, std::numeric_limits<int>::max());
    number->setValue(static_cast<int>(free_key()));
    auto* own = new QCheckBox("Copy the components too");
    own->setToolTip("Off: the copy shares them with the original, so an edit changes both.");
    own->setChecked(true);
    auto* form = new QFormLayout(&dialog);
    form->addRow("New number:", number);
    if (std::string(kind().table) == "Objects") form->addRow(own);
    auto* note = new QLabel(names_.locale().is_loaded() ? "The copy gets the same game text."
                                                        : "No game text is loaded, so the copy has no name in the game.");
    note->setWordWrap(true);
    form->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) duplicate(number->value(), own->isChecked());
}

void RecordPanel::ask_component() {
    QStringList items;
    for (const ComponentType& c : component_types())
        items << QString("%1  %2%3").arg(c.type).arg(c.name, *c.table ? QString("  (%1)").arg(c.table) : QString());
    bool ok = false;
    const QString chosen = QInputDialog::getItem(this, "Add component", "Component:", items, 0, false, &ok);
    if (ok) add_component(chosen.section(' ', 0, 0).toInt());
}

void RecordPanel::remove_record() {
    const Kind& k = kind();
    const QVariant key(key_);
    if (editor_.run(QString("Delete %1 %2").arg(k.table).arg(key_), [&](Batch& b) {
            if (names_.locale().is_loaded())
                for (const auto& [table, id] : texts_of())
                    for (const PhraseKind& p : phrase_kinds())
                        if (table == p.table)
                            for (const QString& language : names_.locale().languages()) b.set_text(phrase_id(p, id), language, QString());
            for (const Link& l : k.owned)
                for (int64_t r : rowids(db_, l.table, l.column, key)) b.remove(l.table, r);
            if (std::string(k.table) == "Objects")
                for (int64_t r : rowids(db_, "ComponentsRegistry", "id", key)) b.remove("ComponentsRegistry", r);
            for (int64_t r : rowids(db_, k.table, k.key, key)) b.remove(k.table, r);
        })) {
        emit status_message(QString("Deleted %1 %2. Undo brings it back.").arg(k.table).arg(key_));
        key_ = -1;
    }
}

} // namespace resource_manager
