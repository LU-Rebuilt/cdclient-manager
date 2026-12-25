#include "form_panel.h"
#include "core/goods.h"
#include "outline_view.h"
#include "picker.h"
#include "picture_dialog.h"
#include "core/client_files.h"
#include "core/item_sources.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>

namespace resource_manager {

const std::vector<TaskType>& task_types() {
    static const std::vector<TaskType> list = {
        {0, "Smash", "Objects", "Objects", nullptr, "What", "Or any of", "How many", ""},
        {1, "Done by a script", "Objects", "Objects", nullptr, "Object", "Or any of", "How many", ""},
        {2, "Quick Build or finish an activity", "Objects", "Objects", nullptr, "What", "Or any of", "How many times", ""},
        {3, "Find collectibles", "Objects", "Objects", nullptr, "What", "Or any of", "How many", ""},
        {4, "Go and talk to", "Objects", nullptr, nullptr, "Whom", "", "Count", ""},
        {5, "Use an emote", "Objects", nullptr, "Emotes", "For whom", "", "Count", "Any of these emotes"},
        {9, "Use an item", "Objects", nullptr, nullptr, "Item", "", "How many", ""},
        {10, "Use a skill", "Objects", "Objects", "SkillBehavior", "On what", "Or any of", "How many times", "Any of these skills"},
        {11, "Get an item", "Objects", "Objects", "", "Item", "Or any of", "How many", "Flags"},
        {12, "Discover a place", nullptr, "", nullptr, "", "Name of the place in the zone", "Count", ""},
        {14, "Score in an activity", "Activities", "", nullptr, "Activity", "What counts", "At least (below 0: at most)", ""},
        {15, "Talk to (no mission of its own)", "Objects", "Objects", nullptr, "Whom", "Or any of", "How many", ""},
        {16, "Complete missions", "Missions", "Missions", nullptr, "Mission", "Or any of", "How many", ""},
        {17, "Earn reputation", nullptr, nullptr, nullptr, "", "", "How much", ""},
        {21, "Collect power-ups", "SkillBehavior", "SkillBehavior", nullptr, "Skill of the power-up", "Or any of", "How much", ""},
        {22, "Tame a pet", "Objects", "Objects", "", "Pet", "Or any of", "How many", "Kind of pet task"},
        {23, "Race", "ZoneTable", "", "", "Track", "Tracks or missions", "Goal", "Kind of race task"},
        {24, "Set a player flag", nullptr, "", nullptr, "", "Any of these flags", "How many", ""},
        {25, "Place models on a property", nullptr, nullptr, nullptr, "", "", "How many", ""},
        {27, "Add behaviors to models", nullptr, nullptr, nullptr, "", "", "How many", ""},
        {30, "Visit properties", "ZoneTable", "ZoneTable", nullptr, "Zone", "Or any of", "How many", ""},
        {32, "Donate", "Objects", nullptr, "", "To what", "", "How many", "Setting"},
    };
    return list;
}

FormPanel::FormPanel(Editor& editor, Names& names, QWidget* parent)
    : QScrollArea(parent), editor_(editor), db_(editor.db()), names_(names) {
    setWidgetResizable(true);
    // Later: a field may still be finishing its own edit.
    auto* later = new QTimer(this);
    later->setSingleShot(true);
    connect(later, &QTimer::timeout, this, [this] {
        if (kind_.empty()) return;
        if (!can_show(kind_, key_)) return clear();
        if (layout_of_rows() != built_) build();
        else for (const auto& refresh : refresh_) refresh();
    });
    connect(&editor_, &Editor::changed, later, qOverload<>(&QTimer::start));
    connect(&editor_, &Editor::failed, later, qOverload<>(&QTimer::start));
}

std::vector<int64_t> FormPanel::rowids_of(const std::string& table, const std::string& column, qlonglong key) const {
    std::vector<int64_t> out;
    if (db_.has_table(table))
        db_.query("SELECT rowid FROM " + DbManager::quoted(table) + " WHERE " + DbManager::quoted(column) + "=? ORDER BY rowid;",
                  [&](sqlite3_stmt* s) { out.push_back(sqlite3_column_int64(s, 0)); }, {key});
    return out;
}

std::optional<int64_t> FormPanel::rowid_of(const std::string& table, const std::string& column, qlonglong key) const {
    const auto all = rowids_of(table, column, key);
    return all.empty() ? std::nullopt : std::optional(all.front());
}

// The component of one type that an object has.
struct Component { int64_t registry = 0; qlonglong id = 0; int users = 0; };
static Component component_of(DbManager& db, qlonglong object, int type) {
    Component c;
    db.query("SELECT rowid, component_id FROM ComponentsRegistry WHERE id=? AND component_type=? LIMIT 1;",
             [&](sqlite3_stmt* s) { c.registry = sqlite3_column_int64(s, 0); c.id = sqlite3_column_int64(s, 1); }, {object, type});
    if (c.id > 0)
        c.users = db.first("SELECT COUNT(DISTINCT id) FROM ComponentsRegistry WHERE component_type=? AND component_id=?;", {type, c.id}).toInt();
    return c;
}

bool FormPanel::can_show(const std::string& kind_table, qlonglong key) const {
    if (!db_.is_open() || key < 0) return false;
    if (kind_table == "Missions") return rowid_of("Missions", "id", key).has_value();
    if (kind_table == "ItemSets") return rowid_of("ItemSets", "setID", key).has_value();
    if (kind_table == "PropertyTemplate") return rowid_of("PropertyTemplate", "id", key).has_value();
    if (kind_table == "ZoneTable") return rowid_of("ZoneTable", "zoneID", key).has_value();
    if (kind_table == "Activities") return rowid_of("Activities", "ActivityID", key).has_value();
    if (kind_table != "Objects" || !rowid_of("Objects", "id", key)) return false;
    const Component item = component_of(db_, key, 11), smash = component_of(db_, key, 7);
    if ((item.id > 0 && rowid_of("ItemComponent", "id", item.id)) || (smash.id > 0 && rowid_of("DestructibleComponent", "id", smash.id))) return true;
    if (const Component shop = component_of(db_, key, 16); shop.id > 0 && rowid_of("VendorComponent", "id", shop.id)) return true;
    for (int type : {30, 46})
        if (const Component car = component_of(db_, key, type); car.id > 0 && rowid_of("VehiclePhysics", "id", car.id)) return true;
    return false;
}

void FormPanel::show_record(const std::string& kind_table, qlonglong key) {
    const bool same = kind_ == kind_table && key_ == key;
    kind_ = kind_table;
    key_ = key;
    const int scroll = verticalScrollBar()->value();
    build();
    verticalScrollBar()->setValue(same ? scroll : 0);
}

void FormPanel::clear() {
    kind_.clear();
    key_ = -1;
    refresh_.clear();
    page_ = nullptr;
    setWidget(new QWidget);
}

std::string FormPanel::layout_of_rows() const {
    std::string out = std::to_string(key_);
    auto list = [&](const std::string& table, const std::string& column, qlonglong key) {
        out += "|" + table;
        for (int64_t r : rowids_of(table, column, key)) out += "," + std::to_string(r);
    };
    if (kind_ == "Missions") {
        for (const char* table : {"Missions", "MissionText", "MissionTasks"}) list(table, "id", key_);
        list("MissionNPCComponent", "missionID", key_);
        // A task's fields depend on its type
        db_.query("SELECT taskType, uid FROM MissionTasks WHERE id=? ORDER BY rowid;", [&](sqlite3_stmt* s) {
            out += "t" + std::to_string(sqlite3_column_int(s, 0)) + "u" + std::to_string(sqlite3_column_int(s, 1));
        }, {key_});
        db_.query("SELECT r.id FROM MissionNPCComponent n JOIN ComponentsRegistry r ON r.component_id=n.id AND r.component_type=73 WHERE n.missionID=?;",
                  [&](sqlite3_stmt* s) { out += "n" + std::to_string(sqlite3_column_int(s, 0)); }, {key_});
    } else if (kind_ == "PropertyTemplate") {
        list("PropertyTemplate", "id", key_);
        out += "z" + db_.first("SELECT mapID FROM PropertyTemplate WHERE id=? LIMIT 1;", {key_}).toString().toStdString();
    } else if (kind_ == "ZoneTable") {
        list("ZoneTable", "zoneID", key_);
        for (const char* table : {"ZoneSummary", "ZoneLoadingTips"})
            if (db_.has_table(table)) list(table, table == std::string("ZoneSummary") ? "zoneID" : "zoneid", key_);
    } else if (kind_ == "Activities") {
        list("Activities", "ActivityID", key_);
        list("ActivityText", "activityID", key_);
        // In the order of the scores; and what they mean depends on the kind
        db_.query("SELECT rowid FROM ActivityRewards WHERE objectTemplate=? ORDER BY activityRating, rowid;", [&](sqlite3_stmt* s) { out += "r" + std::to_string(sqlite3_column_int64(s, 0)); }, {key_});
        out += "b" + db_.first("SELECT leaderboardType FROM Activities WHERE ActivityID=? LIMIT 1;", {key_}).toString().toStdString();
    } else if (kind_ == "ItemSets") {
        list("ItemSets", "setID", key_);
        for (int n = 2; n <= 6; ++n) {
            const qlonglong skills = db_.first("SELECT skillSetWith" + std::to_string(n) + " FROM ItemSets WHERE setID=? LIMIT 1;", {key_}).toLongLong();
            out += "|s" + std::to_string(skills);
            if (skills > 0) list("ItemSetSkills", "SkillSetID", skills);
        }
    } else {
        if (const Component shop = component_of(db_, key_, 16); shop.id > 0) {
            const qlonglong matrix = db_.first("SELECT LootMatrixIndex FROM VendorComponent WHERE id=? LIMIT 1;", {shop.id}).toLongLong();
            out += "|m" + std::to_string(matrix) + "u" + std::to_string(users_of_matrix(db_, matrix));
            for (const Good& g : goods_of(db_, matrix)) out += "," + std::to_string(g.row) + (g.own ? "o" : "");
        }
        for (int type : {2, 7, 11, 16, 30, 31, 46, 60, 63}) {
            const Component c = component_of(db_, key_, type);
            out += "|c" + std::to_string(c.id) + "u" + std::to_string(c.users);
        }
        list("ObjectSkills", "objectTemplate", key_);
    }
    return out;
}

void FormPanel::build() {
    const int scroll = verticalScrollBar()->value();
    refresh_.clear();
    page_ = new QWidget;
    new QVBoxLayout(page_);
    if (kind_ == "Missions") build_mission();
    else if (kind_ == "ItemSets") build_set();
    else if (kind_ == "Activities") build_activity();
    else if (kind_ == "PropertyTemplate") build_property();
    else if (kind_ == "ZoneTable") build_zone();
    else if (const Component item = component_of(db_, key_, 11); item.id > 0 && rowid_of("ItemComponent", "id", item.id)) build_item();
    else build_enemy();
    static_cast<QVBoxLayout*>(page_->layout())->addStretch();
    built_ = layout_of_rows();
    setWidget(page_);
    // Wide enough for its fields: what stands beside it can be narrower
    setMinimumWidth(std::min(page_->minimumSizeHint().width() + verticalScrollBar()->sizeHint().width() + 2 * frameWidth(), 760));
    verticalScrollBar()->setValue(scroll);
}

// ---- fields -----------------------------------------------------------------

QFormLayout* FormPanel::group(const QString& title) {
    auto* box = new QGroupBox(title);
    auto* form = new QFormLayout(box);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    page_->layout()->addWidget(box);
    return form;
}

void FormPanel::add(QFormLayout* form, const QString& label, QWidget* field) { form->addRow(label, field); }

QVariant FormPanel::stored(const Place& p) const {
    try {
        return db_.first("SELECT " + DbManager::quoted(p.column) + " FROM " + DbManager::quoted(p.table) + " WHERE rowid=?;",
                         {static_cast<qlonglong>(p.rowid)});
    } catch (const DbError&) {
        return {};
    }
}

void FormPanel::store(const Place& p, const QVariant& value) {
    if (value != stored(p) || value.isValid() != stored(p).isValid()) editor_.set(p.table, p.rowid, p.column, value);
}

QWidget* FormPanel::line(const Place& p, const QString& tip) {
    auto* edit = new QLineEdit;
    edit->setToolTip(tip);
    auto refresh = [=, this] {
        const QVariant v = stored(p);
        if (edit->text() != DbManager::display(v)) {
            edit->setText(DbManager::display(v));
            edit->setCursorPosition(0);  // a long one from its start
        }
        edit->setPlaceholderText(v.isValid() ? "" : "not set");
    };
    refresh();
    refresh_.push_back(refresh);
    connect(edit, &QLineEdit::editingFinished, this, [=, this] {
        if (!edit->isModified() || edit->text() == DbManager::display(stored(p))) return;
        try {
            for (const ColumnInfo& c : db_.columns(p.table))
                if (c.name == p.column) store(p, DbManager::from_text(c, edit->text()));
        } catch (const DbError& e) {
            const QSignalBlocker block(edit);  // the message takes the focus
            edit->setText(DbManager::display(stored(p)));
            emit editor_.failed(QString::fromUtf8(e.what()));
        }
    });
    return edit;
}

QWidget* FormPanel::flag(const Place& p, const QString& text) {
    auto* box = new QCheckBox(text);
    auto refresh = [=, this] {
        const QSignalBlocker block(box);
        box->setChecked(stored(p).toInt() != 0);
    };
    refresh();
    refresh_.push_back(refresh);
    connect(box, &QCheckBox::clicked, this, [=, this](bool on) { store(p, on ? 1 : 0); });
    return box;
}

namespace {
// The wheel scrolls the form, not the value under it.
class QuietCombo : public QComboBox {
    void wheelEvent(QWheelEvent* e) override { e->ignore(); }
};

class TextEdit : public QPlainTextEdit {
public:
    std::function<void()> done;
protected:
    void focusOutEvent(QFocusEvent* e) override {
        QPlainTextEdit::focusOutEvent(e);
        if (done) done();
    }
};
} // namespace

QWidget* FormPanel::choice(const Place& p, const Choices& choices) {
    auto* box = new QuietCombo;
    auto refresh = [=, this] {
        const QSignalBlocker block(box);
        const QVariant v = stored(p);
        box->clear();
        int current = -1;
        for (const auto& [value, name] : choices) {
            if (value == v && value.isValid() == v.isValid()) current = box->count();
            box->addItem(name, value);
        }
        if (current < 0) {  // something else is stored: keep it as a choice
            current = box->count();
            box->addItem(v.isValid() ? DbManager::display(v) : "not set", v);
        }
        box->setCurrentIndex(current);
    };
    refresh();
    refresh_.push_back(refresh);
    connect(box, &QComboBox::activated, this, [=, this](int i) { store(p, box->itemData(i)); });
    return box;
}

QWidget* FormPanel::suggestions(const Place& p) {
    auto* edit = static_cast<QLineEdit*>(line(p));
    QStringList values;
    db_.query("SELECT DISTINCT " + DbManager::quoted(p.column) + " FROM " + DbManager::quoted(p.table) + " WHERE " +
                  DbManager::quoted(p.column) + " <> '' ORDER BY 1;",
              [&](sqlite3_stmt* s) { values << db_.value(s, 0).toString(); });
    auto* completer = new QCompleter(values, edit);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    edit->setCompleter(completer);
    auto* open = new QPushButton("▾");
    open->setFixedWidth(28);
    open->setToolTip("The values other rows have");
    connect(open, &QPushButton::clicked, edit, [=] {
        completer->setCompletionPrefix("");
        edit->setFocus();
        completer->complete();
    });
    return row_of({edit, open});
}

QWidget* FormPanel::reference(const Place& p, const std::string& table, const std::string& key) {
    auto* label = new QLabel;
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* go = new QPushButton("Open");
    auto* none = new QPushButton("None");
    auto refresh = [=, this] {
        const qlonglong id = stored(p).toLongLong();
        QString shown = id > 0 ? QString("%1  %2").arg(id).arg(names_.name(table, id)) : "none";
        if (id > 0 && !rowid_of(table, key, id)) shown += " (not there)";
        label->setText(shown);
        label->setToolTip(shown);
        go->setEnabled(id > 0);
        none->setEnabled(id > 0);
    };
    refresh();
    refresh_.push_back(refresh);
    auto* choose = button("Choose…", [=, this] {
        if (const auto id = pick(this, names_, table, key, stored(p).toLongLong())) store(p, *id);
    });
    connect(go, &QPushButton::clicked, this, [=, this] { emit open_record(table, stored(p).toLongLong()); });
    // What other rows of the column have for "none"
    connect(none, &QPushButton::clicked, this, [=, this] {
        const QString usual = db_.first("SELECT CASE WHEN SUM(" + DbManager::quoted(p.column) + " = -1) > SUM(" + DbManager::quoted(p.column) +
                                        " IS NULL) THEN '-1' ELSE '' END FROM " + DbManager::quoted(p.table) + ";").toString();
        store(p, usual.isEmpty() ? QVariant() : QVariant(-1));
    });
    auto* row = row_of({label, choose, go, none});
    static_cast<QHBoxLayout*>(row->layout())->setStretch(0, 1);
    return row;
}

QWidget* FormPanel::icon(const Place& p) {
    auto* picture = new QLabel;
    picture->setFixedSize(48, 48);
    picture->setAlignment(Qt::AlignCenter);
    auto* fresh = button("New picture…", [=, this] { ask_new_icon(this, editor_, p.table, p.rowid, p.column); });
    fresh->setToolTip("From a PNG, JPG, BMP, TGA or DDS: makes the game's file, and a new row of Icons for it");
    auto* save = button("Save as PNG…", [=, this] { save_icon(this, editor_, p.table, p.rowid, p.column); });
    auto refresh = [=, this] {
        const QImage image = read_dds(icon_file(db_, p.table, p.rowid, p.column));
        picture->setPixmap(image.isNull() ? QPixmap() : QPixmap::fromImage(image).scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        save->setEnabled(!image.isNull());
    };
    refresh();
    refresh_.push_back(refresh);
    auto* buttons = row_of({fresh, save});
    static_cast<QHBoxLayout*>(buttons->layout())->addStretch();
    auto* right = new QWidget;
    auto* lines = new QVBoxLayout(right);
    lines->setContentsMargins(0, 0, 0, 0);
    lines->addWidget(reference(p, "Icons", "IconID"));
    lines->addWidget(buttons);
    return row_of({picture, right});
}

QWidget* FormPanel::id_list(const Place& p, const std::string& table) {
    auto* edit = line(p, "Numbers with commas between them");
    auto* names = new QLabel;
    names->setWordWrap(true);
    names->setStyleSheet("color: gray;");
    auto refresh = [=, this] {
        QStringList out;
        static const QRegularExpression number("-?\\d+");
        const QString text = stored(p).toString();
        for (auto it = number.globalMatch(text); it.hasNext() && out.size() < 12;) {
            const qlonglong id = it.next().captured().toLongLong();
            if (id > 0) out << QString("%1 %2").arg(id).arg(names_.name(table, id));
        }
        if (out.size() == 12) out << "…";
        names->setText(out.join("  ·  "));
        names->setVisible(!out.isEmpty());
    };
    refresh();
    refresh_.push_back(refresh);
    const std::string key = table == "Activities" ? "ActivityID" : table == "SkillBehavior" ? "skillID" : table == "ZoneTable" ? "zoneID" : "id";
    auto* more = button("Add…", [=, this] {
        const auto id = pick(this, names_, table, key);
        if (!id) return;
        const QString now = stored(p).toString().trimmed();
        store(p, now.isEmpty() ? QString::number(*id) : now + "," + QString::number(*id));
    });
    auto* box = new QWidget;
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(row_of({edit, more}));
    layout->addWidget(names);
    return box;
}

QWidget* FormPanel::text(const PhraseKind& kind, qlonglong key) {
    const QString id = phrase_id(kind, key);
    auto now = [=, this] { return names_.locale().text(id, names_.language()); };
    auto save = [=, this](const QString& text) {
        const QString old = now();
        if (text == old || (text.isEmpty() && old.isNull())) return;
        const QString language = names_.language().isEmpty() ? names_.locale().languages().value(0) : names_.language();
        editor_.set_text(id, language, text.isEmpty() ? QString() : text);
    };
    const bool loaded = names_.locale().is_loaded();
    const QString hint = loaded ? "no text" : "File > Load game text to see and edit this";
    if (!kind.long_text) {
        auto* edit = new QLineEdit;
        edit->setEnabled(loaded);
        edit->setPlaceholderText(hint);
        edit->setToolTip(id);
        auto refresh = [=] { if (edit->text() != now()) edit->setText(now()); };
        refresh();
        refresh_.push_back(refresh);
        connect(edit, &QLineEdit::editingFinished, this, [=] { if (edit->isModified()) save(edit->text()); });
        return edit;
    }
    auto* edit = new TextEdit;
    edit->setEnabled(loaded);
    edit->setPlaceholderText(hint);
    edit->setToolTip(id);
    edit->setTabChangesFocus(true);
    auto refresh = [=] {
        if (edit->document()->isModified() || edit->property("shown").toString() != now()) edit->setPlainText(now());
        edit->setProperty("shown", now());
        edit->document()->setModified(false);
        const int lines = std::clamp(static_cast<int>(now().size() / 90 + now().count('\n')) + 1, 1, 6);
        edit->setFixedHeight(edit->fontMetrics().lineSpacing() * (lines + 1) + 8);
    };
    refresh();
    refresh_.push_back(refresh);
    edit->done = [=] {
        if (!edit->document()->isModified()) return;
        // Not toPlainText(), which turns no-break spaces into spaces
        QString text = edit->document()->toRawText();
        save(text.replace(QChar(0x2029), '\n').replace(QChar(0x2028), '\n'));
    };
    return edit;
}

QWidget* FormPanel::button(const QString& text, std::function<void()> action) {
    auto* b = new QPushButton(text);
    connect(b, &QPushButton::clicked, this, std::move(action));
    return b;
}

QWidget* FormPanel::row_of(std::initializer_list<QWidget*> widgets) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    for (QWidget* w : widgets) {
        if (qobject_cast<QPushButton*>(w)) w->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        layout->addWidget(w);
    }
    return row;
}

// ---- missions ---------------------------------------------------------------

static const PhraseKind& phrase_kind(const std::string& table, const std::string& suffix) {
    for (const PhraseKind& k : phrase_kinds())
        if (table == k.table && suffix == k.suffix) return k;
    static const PhraseKind none{"", "", "", false};
    return none;
}

void FormPanel::build_mission() {
    const auto row = rowid_of("Missions", "id", key_);
    if (!row) return;
    auto at = [&](const char* column) { return Place{"Missions", *row, column}; };

    auto* form = group("Mission");
    add(form, "Name", text(phrase_kind("Missions", "name"), key_));
    add(form, "Kind", choice(at("isMission"), {{1, "Mission"}, {0, "Achievement"}}));
    add(form, "Type", row_of({suggestions(at("defined_type")), new QLabel("in"), suggestions(at("defined_subtype"))}));
    add(form, "Icon", icon(at("missionIconID")));
    add(form, "Needs these first", id_list(at("prereqMissionID"), "Missions"));
    add(form, "", row_of({flag(at("repeatable"), "Can be repeated"), new QLabel("again after"), line(at("cooldownTime"), "Missions.cooldownTime"),
                          flag(at("isRandom"), "Chosen at random"), new QLabel("from"), line(at("randomPool"), "Numbers of missions")}));
    add(form, "Order in the passport", line(at("UISortOrder")));
    add(form, "Only with feature", suggestions(at("gate_version")));

    form = group("Who gives it");
    add(form, "Offered by", reference(at("offer_objectID"), "Objects", "id"));
    add(form, "Turned in to", reference(at("target_objectID"), "Objects", "id"));
    for (int64_t npc : rowids_of("MissionNPCComponent", "missionID", key_)) {
        QStringList objects;
        db_.query("SELECT r.id FROM MissionNPCComponent n JOIN ComponentsRegistry r ON r.component_id=n.id AND r.component_type=73 WHERE n.rowid=?;",
                  [&](sqlite3_stmt* s) {
                      const qlonglong id = sqlite3_column_int64(s, 0);
                      objects << QString("%1 %2").arg(id).arg(names_.name("Objects", id));
                  }, {static_cast<qlonglong>(npc)});
        auto* who = new QLabel(objects.isEmpty() ? "an NPC no object uses" : objects.join(", "));
        who->setWordWrap(true);
        auto* line = row_of({who, flag({"MissionNPCComponent", npc, "offersMission"}, "offers"),
                             flag({"MissionNPCComponent", npc, "acceptsMission"}, "accepts"),
                             button("Remove", [this, npc] { editor_.remove("MissionNPCComponent", {npc}); })});
        static_cast<QHBoxLayout*>(line->layout())->setStretch(0, 1);
        add(form, "In the list of", line);
    }
    form->addRow("", button("Add an NPC…", [this] {
        if (const auto id = pick(this, names_, "Objects", "id")) add_giver(*id);
    }));

    int number = 0;
    for (int64_t task : rowids_of("MissionTasks", "id", key_)) {
        auto part = [&](const char* column) { return Place{"MissionTasks", task, column}; };
        const QVariant type = stored(part("taskType"));
        form = group(QString("Task %1").arg(++number));
        Choices types;
        const TaskType* t = nullptr;
        for (const TaskType& known : task_types()) {
            types.emplace_back(known.type, known.name);
            if (type.isValid() && known.type == type.toInt()) t = &known;
        }
        add(form, "Do what", row_of({choice(part("taskType"), types), button("Delete task", [this, task] { editor_.remove("MissionTasks", {task}); })}));
        const qlonglong uid = stored(part("uid")).toLongLong();
        add(form, "Text", text(phrase_kind("MissionTasks", "description"), uid));
        auto key_of = [](const std::string& table) {
            for (const Relation& r : relations())
                if (table == r.parent) return std::string(r.parent_column);
            return std::string("id");
        };
        if (!t || t->target) {
            if (t && *t->target) add(form, t->target_label, reference(part("target"), t->target, key_of(t->target)));
            else add(form, t ? t->target_label : "target", line(part("target")));
        }
        if (!t || t->group) {
            if (t && *t->group) add(form, t->group_label, id_list(part("targetGroup"), t->group));
            else add(form, t ? t->group_label : "targetGroup", line(part("targetGroup")));
        }
        if (!t || t->param) {
            if (t && *t->param) add(form, t->param_label, id_list(part("taskParam1"), t->param));
            else add(form, t ? t->param_label : "taskParam1", line(part("taskParam1")));
        }
        add(form, t ? t->count_label : "targetValue", line(part("targetValue")));
        add(form, "Icon", icon(part("IconID")));
        add(form, "Large icon", icon(part("largeTaskIconID")));
    }
    auto* kinds = new QuietCombo;
    for (const TaskType& t : task_types()) kinds->addItem(t.name, t.type);
    auto* more = row_of({kinds, button("Add task", [this, kinds] { add_task(kinds->currentData().toInt()); })});
    static_cast<QHBoxLayout*>(more->layout())->addStretch();
    page_->layout()->addWidget(more);

    auto items = [&](QFormLayout* to, const char* suffix, const char* count_suffix) {
        for (int i = 1; i <= 4; ++i) {
            const std::string column = "reward_item" + std::to_string(i);
            auto* count = line({"Missions", *row, column + count_suffix}, "How many");
            count->setFixedWidth(70);
            auto* one = row_of({reference({"Missions", *row, column + suffix}, "Objects", "id"), new QLabel("×"), count});
            static_cast<QHBoxLayout*>(one->layout())->setStretch(0, 1);
            add(to, QString("Item %1").arg(i), one);
        }
    };
    form = group("Rewards");
    add(form, "", flag(at("isChoiceReward"), "The player chooses one of the items"));
    items(form, "", "_count");
    add(form, "Coins", line(at("reward_currency")));
    add(form, "U-Score", line(at("LegoScore")));
    add(form, "Reputation", line(at("reward_reputation")));
    add(form, "Emote", reference(at("reward_emote"), "Emotes", "id"));
    add(form, "More of", row_of({new QLabel("health"), line(at("reward_maxhealth")), new QLabel("imagination"), line(at("reward_maximagination")),
                                 new QLabel("backpack"), line(at("reward_maxinventory")), new QLabel("models"), line(at("reward_maxmodel"))}));
    form = group("Rewards when repeated");
    items(form, "_repeatable", "_repeat_count");
    add(form, "Coins", line(at("reward_currency_repeatable")));

    form = group("What is said");
    for (const PhraseKind& k : phrase_kinds())
        if (std::string(k.table) == "MissionText") add(form, k.label, text(k, key_));
    if (const auto said = rowid_of("MissionText", "id", key_)) add(form, "Icon when turned in", icon({"MissionText", *said, "turnInIconID"}));
    else
        form->addRow("", button("Add the MissionText row (animations and sounds)", [this] { editor_.insert("MissionText", {{"id", key_}, {"localize", 1}}); }));
}

bool FormPanel::add_task(int type) {
    const qlonglong mission = key_;
    return editor_.run("Add mission task", [&](Batch& b) {
        const qlonglong uid = db_.first("SELECT COALESCE(MAX(uid),0)+1 FROM MissionTasks;").toLongLong();
        // As most tasks of the game have them
        b.insert("MissionTasks", {{"id", mission}, {"locStatus", 2}, {"taskType", type}, {"target", 0}, {"targetValue", 1},
                                  {"uid", uid}, {"localize", 1}});
    });
}

bool FormPanel::add_giver(qlonglong object) {
    const qlonglong mission = key_;
    return editor_.run("Add mission NPC", [&](Batch& b) {
        qlonglong component = component_of(db_, object, 73).id;
        if (component <= 0) {
            component = db_.first("SELECT COALESCE(MAX(id),0)+1 FROM MissionNPCComponent;").toLongLong();
            b.insert("ComponentsRegistry", {{"id", object}, {"component_type", 73}, {"component_id", component}});
        }
        b.insert("MissionNPCComponent", {{"id", component}, {"missionID", mission}, {"offersMission", 1}, {"acceptsMission", 1}});
        const auto row = rowid_of("Missions", "id", mission);
        for (const char* column : {"offer_objectID", "target_objectID"})
            if (row && stored({"Missions", *row, column}).toLongLong() <= 0) b.set("Missions", *row, column, object);
    });
}

void FormPanel::share_note(QFormLayout* form, int64_t registry, int users) {
    if (users < 2) return;
    auto* note = row_of({new QLabel(QString("Shared with %1 other objects: an edit here changes them too.").arg(users - 1)),
                         button("Give this one its own copy", [this, registry] { emit separate_component(registry); })});
    form->addRow(note);
}

// ---- items ------------------------------------------------------------------

void FormPanel::build_item() {
    const auto object = rowid_of("Objects", "id", key_);
    const Component item = component_of(db_, key_, 11), render = component_of(db_, key_, 2);
    const auto row = rowid_of("ItemComponent", "id", item.id);
    if (!object || !row) return;
    auto at = [&](const char* column) { return Place{"ItemComponent", *row, column}; };
    auto shared = [&](QFormLayout* form, const Component& c) { share_note(form, c.registry, c.users); };

    auto* form = group("Item");
    add(form, "Name", text(phrase_kind("Objects", "name"), key_));
    add(form, "Description", text(phrase_kind("Objects", "description"), key_));
    add(form, "Name in the database", line({"Objects", *object, "name"}));
    shared(form, item);
    Choices types;
    if (db_.has_table("mapItemTypes"))
        db_.query("SELECT id, description FROM mapItemTypes ORDER BY id;",
                  [&](sqlite3_stmt* s) { types.emplace_back(db_.value(s, 0), db_.value(s, 1).toString()); });
    add(form, "Type", choice(at("itemType"), types));
    add(form, "Worn on", suggestions(at("equipLocation")));
    add(form, "Rarity", choice(at("rarity"), {{1, "1"}, {2, "2"}, {3, "3"}, {4, "4"}, {5, "5"}}));
    add(form, "Fits in one slot", line(at("stackSize"), "ItemComponent.stackSize; many items have 0"));
    add(form, "Needs", id_list(at("reqPrecondition"), "Preconditions"));
    add(form, "", row_of({flag(at("isBOP"), "Bound when picked up"), flag(at("isBOE"), "Bound when worn"), flag(at("isUnique"), "Only one"),
                          flag(at("isTwoHanded"), "Two hands"), flag(at("isKitPiece"), "Part of a set")}));

    form = group("Price");
    add(form, "Value in coins", line(at("baseValue")));
    add(form, "Other currency", row_of({reference(at("currencyLOT"), "Objects", "id"), new QLabel("×"), line(at("altCurrencyCost"))}));
    add(form, "Commendation", row_of({reference(at("commendationLOT"), "Objects", "id"), new QLabel("×"), line(at("commendationCost"))}));

    if (const auto look = render.id > 0 ? rowid_of("RenderComponent", "id", render.id) : std::nullopt) {
        form = group("Look");
        shared(form, render);
        add(form, "Model", line({"RenderComponent", *look, "render_asset"}));
        add(form, "Icon", icon({"RenderComponent", *look, "IconID"}));
        add(form, "Icon file", line({"RenderComponent", *look, "icon_asset"}));
    }

    form = group("Skills");
    for (int64_t skill : rowids_of("ObjectSkills", "objectTemplate", key_)) {
        auto* one = row_of({reference({"ObjectSkills", skill, "skillID"}, "SkillBehavior", "skillID"),
                            choice({"ObjectSkills", skill, "castOnType"},
                                   {{0, "0: when used"}, {1, "1: while worn"}, {2, "2: when picked up"}, {3, "3: used from the bag"},
                                    {4, "4: used from the bag"}, {5, "5: skill of a faction"}, {6, "6: weapon of a car"}}),
                            button("Remove", [this, skill] { editor_.remove("ObjectSkills", {skill}); })});
        static_cast<QHBoxLayout*>(one->layout())->setStretch(0, 1);
        form->addRow(one);
    }
    form->addRow(button("Add skill…", [this] {
        if (const auto skill = pick(this, names_, "SkillBehavior", "skillID")) add_skill(*skill);
    }));

    if (const Component part = component_of(db_, key_, 63); part.id > 0) build_car_part(part.registry, part.id, part.users);
    build_vehicle();

    // ItemSets.itemIDs is a text: "7356, 7370, 7382"
    QStringList sets;
    db_.query("SELECT setID, itemIDs FROM ItemSets;", [&](sqlite3_stmt* s) {
        const qlonglong set = sqlite3_column_int64(s, 0);
        static const QRegularExpression separators("[,\\s]+");
        if (db_.text(s, 1).split(separators).contains(QString::number(key_)))
            sets << QString("%1 %2").arg(set).arg(names_.name("ItemSets", set));
    });
    if (!sets.isEmpty()) add(group("Set bonuses"), "Part of", new QLabel(sets.join(", ")));
}

bool FormPanel::add_skill(qlonglong skill) {
    const qlonglong object = key_;
    return editor_.run("Add skill", [&](Batch& b) {
        b.insert("ObjectSkills", {{"objectTemplate", object}, {"skillID", skill}, {"castOnType", 0}, {"AICombatWeight", 0}});
        // Nearly every object with skills has the skill component (type 9).
        if (component_of(db_, object, 9).registry == 0)
            b.insert("ComponentsRegistry", {{"id", object}, {"component_type", 9}, {"component_id", 0}});
    });
}

// ---- enemies and other things to smash --------------------------------------

void FormPanel::build_shop() {
    const Component shop = component_of(db_, key_, 16);
    const auto row = shop.id > 0 ? rowid_of("VendorComponent", "id", shop.id) : std::nullopt;
    if (!row) return;
    auto at = [&](const char* column) { return Place{"VendorComponent", *row, column}; };
    auto* form = group("Shop");
    share_note(form, shop.registry, shop.users);
    add(form, "Players pay", row_of({new QLabel("value ×"), line(at("buyScalar")), new QLabel("and get, value ×"), line(at("sellScalar"))}));
    add(form, "New goods every", row_of({line(at("refreshTimeSeconds")), new QLabel("seconds")}));
    const qlonglong matrix = stored(at("LootMatrixIndex")).toLongLong();
    add(form, "Loot matrix", line(at("LootMatrixIndex"), "Its list of goods. All of it: see Loot & Vendors"));
    const int users = matrix > 0 ? users_of_matrix(db_, matrix) : 0;
    const bool there = matrix > 0 && db_.first("SELECT 1 FROM LootMatrixIndex WHERE LootMatrixIndex=?;", {matrix}).isValid();
    if (!there || users > 1)
        form->addRow(row_of({new QLabel(!there ? QString("It has no list of goods.") : QString("%1 others have this list too.").arg(users - 1)),
                             button(there ? "Give this one its own copy" : "Make one", [this] { own_goods(); })}));
    if (!there) return;
    auto* list = new QTreeWidget;
    list->setHeaderLabels({"Sells", "Number"});
    list->setRootIsDecorated(false);
    list->setFixedHeight(190);
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    connect(list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit open_record("Objects", item->data(1, Qt::DisplayRole).toLongLong()); });
    for (const Good& g : goods_of(db_, matrix)) {
        auto* item = new QTreeWidgetItem(list, {names_.name("Objects", g.item)});
        item->setData(1, Qt::DisplayRole, g.item);
        item->setData(0, Qt::UserRole, static_cast<qlonglong>(g.row));
        item->setData(1, Qt::UserRole, g.own && users < 2);
        if (!g.own) item->setToolTip(0, "In a table of loot that others use too: change it in Loot & Vendors");
    }
    form->addRow(list);
    auto* remove = button("Remove", [this, list] {
        if (const auto* item = list->currentItem()) editor_.remove("LootTable", {item->data(0, Qt::UserRole).toLongLong()});
    });
    remove->setEnabled(false);
    connect(list, &QTreeWidget::currentItemChanged, remove, [remove](QTreeWidgetItem* item) { remove->setEnabled(item && item->data(1, Qt::UserRole).toBool()); });
    remove->setToolTip("Only for goods in a table of loot that nothing else uses");
    form->addRow(row_of({button("Add item…", [this] {
                             if (const auto item = pick(this, names_, "Objects", "id")) add_good(*item);
                         }), remove}));
}

bool FormPanel::own_goods() {
    const Component shop = component_of(db_, key_, 16);
    const auto row = rowid_of("VendorComponent", "id", shop.id);
    if (!row) return false;
    return editor_.run("Own list of goods", [&](Batch& b) {
        const qlonglong was = stored({"VendorComponent", *row, "LootMatrixIndex"}).toLongLong();
        b.set("VendorComponent", *row, "LootMatrixIndex", new_goods(b, was));
    });
}

bool FormPanel::add_good(qlonglong item) {
    const Component shop = component_of(db_, key_, 16);
    const auto row = rowid_of("VendorComponent", "id", shop.id);
    if (!row) return false;
    return editor_.run("Add goods", [&](Batch& b) { resource_manager::add_good(b, stored({"VendorComponent", *row, "LootMatrixIndex"}).toLongLong(), item); });
}

void FormPanel::build_enemy() {
    const auto object = rowid_of("Objects", "id", key_);
    const Component smash = component_of(db_, key_, 7), fight = component_of(db_, key_, 60), move = component_of(db_, key_, 31);
    const auto row = rowid_of("DestructibleComponent", "id", smash.id);
    if (!object) return;
    if (!row) {  // only a vehicle
        auto* form = group("Object");
        add(form, "Name", text(phrase_kind("Objects", "name"), key_));
        add(form, "Name in the database", line({"Objects", *object, "name"}));
        build_vehicle();
        build_shop();
        return;
    }
    auto at = [&](const char* column) { return Place{"DestructibleComponent", *row, column}; };
    auto pair = [&](const QString& a, QWidget* x, const QString& b, QWidget* y) { return row_of({new QLabel(a), x, new QLabel(b), y}); };

    auto* form = group("Object");
    add(form, "Name", text(phrase_kind("Objects", "name"), key_));
    add(form, "Name in the database", line({"Objects", *object, "name"}));
    add(form, "Type", suggestions({"Objects", *object, "type"}));
    add(form, "", flag({"Objects", *object, "nametag"}, "Shows its name over its head"));

    form = group("Health and faction");
    share_note(form, smash.registry, smash.users);
    add(form, "Health", line(at("life")));
    add(form, "Armor", line(at("armor")));
    add(form, "Imagination", line(at("imagination")));
    add(form, "Level", line(at("level"), "Also decides how many coins it drops"));
    add(form, "Faction", faction(at("faction")));
    add(form, "When it dies", choice(at("death_behavior"), {{0, "It goes after 12 seconds"}, {2, "It goes at once"}, {1, "It stays"}, {-1, "It does not die"}}));
    add(form, "", row_of({flag(at("isSmashable"), "Can be smashed"), flag(at("isnpc"), "Is an NPC")}));
    add(form, "Order as a target", line(at("attack_priority"), "For skills that choose by it: the lowest number first. Most have 1"));

    build_vehicle();
    build_shop();
    const auto ai = fight.id > 0 ? rowid_of("BaseCombatAIComponent", "id", fight.id) : std::nullopt;
    if (ai) {
        auto ai_at = [&](const char* column) { return Place{"BaseCombatAIComponent", *ai, column}; };
        form = group("How it fights");
        share_note(form, fight.registry, fight.users);
        // Names and roles as in LEGO's own tables
        add(form, "Behavior", choice(ai_at("behaviorType"), {{0, "Passive"}, {1, "Aggressive"}, {2, "Turret, passive"}, {3, "Turret, aggressive"}}));
        Choices roles;
        if (db_.has_table("AICombatRoles"))
            db_.query("SELECT r.id, r.preferredRole, r.specificMinRange, r.specificMaxRange, (SELECT c.id FROM BaseCombatAIComponent b JOIN ComponentsRegistry c"
                      " ON c.component_id=b.id AND +c.component_type=60 WHERE b.combatRole=r.id LIMIT 1) FROM AICombatRoles r ORDER BY r.id;",
                      [&](sqlite3_stmt* s) {
                          const int role = sqlite3_column_int(s, 1);
                          QString name = QString("%1  %2").arg(sqlite3_column_int(s, 0)).arg(role == 0 ? "melee" : role == 1 ? "ranged" : "support");
                          if (sqlite3_column_type(s, 3) != SQLITE_NULL)
                              name += QString(", %1 to %2 away").arg(DbManager::display(db_.value(s, 2)), DbManager::display(db_.value(s, 3)));
                          if (const qlonglong user = sqlite3_column_int64(s, 4); user > 0) name += ", as " + names_.name("Objects", user);
                          roles.emplace_back(db_.value(s, 0), name);
                      });
        add(form, "Role", choice(ai_at("combatRole"), roles));
        add(form, "Notices players within", line(ai_at("aggroRadius")));
        add(form, "Stays within", pair("gives up at", line(ai_at("softTetherRadius")), "never farther than", line(ai_at("hardTetherRadius"))));
        add(form, "Speed", pair("in pursuit", line(ai_at("pursuitSpeed")), "going back", line(ai_at("tetherSpeed"))));
        add(form, "Seconds", pair("before it starts", line(ai_at("combatStartDelay")), "after it appears", line(ai_at("spawnTimer"))));
        add(form, "Between attacks", pair("from", line(ai_at("minRoundLength")), "to", line(ai_at("maxRoundLength"))));
    } else {
        page_->layout()->addWidget(row_of({new QLabel("It does not fight."), button("Let it fight", [this] { add_combat(); })}));
    }

    form = group("Skills");
    for (int64_t skill : rowids_of("ObjectSkills", "objectTemplate", key_)) {
        auto* weight = line({"ObjectSkills", skill, "AICombatWeight"}, "How often it picks this one, against the weights of the others");
        weight->setFixedWidth(60);
        auto* one = row_of({reference({"ObjectSkills", skill, "skillID"}, "SkillBehavior", "skillID"), new QLabel("weight"), weight,
                            button("Remove", [this, skill] { editor_.remove("ObjectSkills", {skill}); })});
        static_cast<QHBoxLayout*>(one->layout())->setStretch(0, 1);
        form->addRow(one);
    }
    form->addRow(skill_shares());
    form->addRow(button("Add skill…", [this] {
        if (const auto skill = pick(this, names_, "SkillBehavior", "skillID")) add_skill(*skill);
    }));

    form = group("Drops");
    add(form, "Loot matrix", line(at("LootMatrixIndex"), "Which items: see Loot & Vendors"));
    form->addRow(drops(at("LootMatrixIndex")));
    form->addRow(button("Smash it 10,000 times…", [this] { emit try_loot(key_); }));
    add(form, "Coins", row_of({line(at("CurrencyIndex"), "CurrencyTable.currencyIndex"), coins(at("CurrencyIndex"), at("level"))}));

    if (const auto walk = move.id > 0 ? rowid_of("MovementAIComponent", "id", move.id) : std::nullopt) {
        auto walk_at = [&](const char* column) { return Place{"MovementAIComponent", *walk, column}; };
        form = group("How it walks around");
        share_note(form, move.registry, move.users);
        add(form, "Kind", suggestions(walk_at("MovementType")));
        add(form, "Goes in % of the cases", line(walk_at("WanderChance")));
        add(form, "Rests for seconds", pair("from", line(walk_at("WanderDelayMin")), "to", line(walk_at("WanderDelayMax"))));
        add(form, "Speed", line(walk_at("WanderSpeed")));
        add(form, "Within", line(walk_at("WanderRadius")));
    } else if (ai) {
        page_->layout()->addWidget(row_of({new QLabel("It stands where it is placed."), button("Let it walk around", [this] { add_wander(); })}));
    }
}

QWidget* FormPanel::faction(const Place& p) {
    auto* box = new QuietCombo;
    box->addItem("-1  none", -1);
    if (db_.has_table("Factions"))
        db_.query("SELECT DISTINCT faction FROM Factions ORDER BY faction;", [&](sqlite3_stmt* s) {
            const int id = sqlite3_column_int(s, 0);
            box->addItem(QString("%1  %2").arg(id).arg(faction_name(id)), id);
        });
    auto* against = new QLabel;
    against->setWordWrap(true);
    against->setStyleSheet("color: gray;");
    auto refresh = [=, this] {
        const QSignalBlocker block(box);
        // The game goes by factionList, which can hold several.
        const QString text = stored({p.table, p.rowid, "factionList"}).toString().trimmed();
        const QVariant now = text.isEmpty() ? stored(p) : QVariant(text);
        bool one = false;
        const int number = now.toString().toInt(&one);
        int row = one ? box->findData(number) : -1;
        if (row < 0) {
            box->addItem(now.isValid() ? now.toString() : "not set", now);
            row = box->count() - 1;
        }
        box->setCurrentIndex(row);
        QStringList enemies;
        for (const QString& mine : now.toString().split(',', Qt::SkipEmptyParts))
            for (const QString& other : db_.first("SELECT enemyList FROM Factions WHERE faction=? LIMIT 1;", {mine.toInt()}).toString().split(',', Qt::SkipEmptyParts)) {
                const QString name = faction_name(other.toInt()), shown = name.isEmpty() ? other.trimmed() : name;
                if (!enemies.contains(shown)) enemies << shown;
            }
        against->setText(enemies.isEmpty() ? "" : "Attacks: " + enemies.join(", "));
        against->setVisible(!enemies.isEmpty());
    };
    refresh();
    refresh_.push_back(refresh);
    // The game's rows have the same number in both columns.
    connect(box, &QComboBox::activated, this, [=, this](int i) {
        const QVariant value = box->itemData(i);
        if (value.toString() == stored({p.table, p.rowid, "factionList"}).toString() && value == stored(p)) return;
        editor_.run("Faction", [&](Batch& b) {
            b.set(p.table, p.rowid, "faction", value.toString().contains(',') ? QVariant(value.toString().section(',', 0, 0).toInt()) : value);
            b.set(p.table, p.rowid, "factionList", value.toString());
        });
    });
    auto* both = new QWidget;
    auto* layout = new QVBoxLayout(both);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(box);
    layout->addWidget(against);
    return both;
}

QWidget* FormPanel::skill_shares() {
    auto* label = new QLabel;
    label->setWordWrap(true);
    label->setStyleSheet("color: gray;");
    auto refresh = [=, this] {
        struct Skill { qlonglong id; int weight; QVariant cooldown; };
        std::vector<Skill> skills;
        int all = 0;
        db_.query("SELECT s.skillID, s.AICombatWeight, (SELECT cooldown FROM SkillBehavior WHERE skillID=s.skillID LIMIT 1) FROM ObjectSkills s WHERE s.objectTemplate=? ORDER BY s.rowid;",
                  [&](sqlite3_stmt* s) {
                      skills.push_back({sqlite3_column_int64(s, 0), std::max(sqlite3_column_int(s, 1), 0), db_.value(s, 2)});
                      all += skills.back().weight;
                  }, {key_});
        QStringList out;
        for (const Skill& s : skills)
            out << QString("%1: %2 %, again after %3 s").arg(s.id).arg(all > 0 ? qRound(100.0 * s.weight / all) : 0).arg(DbManager::display(s.cooldown.isValid() ? s.cooldown : QVariant(0)));
        label->setText(out.join("  ·  "));
        label->setVisible(all > 0);
    };
    refresh();
    refresh_.push_back(refresh);
    return label;
}

QWidget* FormPanel::drops(const Place& matrix) {
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({"Item", "Chance", "Number"});
    tree->setRootIsDecorated(false);
    tree->setFixedHeight(190);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->headerItem()->setToolTip(1, "Of at least one, each time. The game's server is not public: this is how DarkflameServer draws loot.");
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit open_record("Objects", item->data(2, Qt::DisplayRole).toLongLong()); });
    auto refresh = [=, this] {
        const QVariant index = stored(matrix);
        tree->clear();
        const auto items = index.toLongLong() > 0 ? contents_of(db_, index.toLongLong()) : std::vector<std::pair<qlonglong, double>>();
        for (const auto& [lot, chance] : items) {
            auto* item = new QTreeWidgetItem(tree, {names_.name("Objects", lot), chance_text(chance)});
            item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
            item->setData(2, Qt::DisplayRole, lot);
        }
        tree->setVisible(!items.empty());
    };
    refresh();
    refresh_.push_back(refresh);
    return tree;
}

QWidget* FormPanel::coins(const Place& index, const Place& level) {
    auto* label = new QLabel;
    auto refresh = [=, this] {
        QString text;
        if (const qlonglong table = stored(index).toLongLong(); table > 0) {
            text = "no such table";
            // The row of its own level, else of level 1
            db_.query("SELECT minvalue, maxvalue FROM CurrencyTable WHERE currencyIndex=? AND npcminlevel IN (?,1) ORDER BY npcminlevel=1 LIMIT 1;",
                      [&](sqlite3_stmt* s) {
                          const int least = sqlite3_column_int(s, 0), most = sqlite3_column_int(s, 1);
                          text = least == most ? QString("%1 coins").arg(least) : QString("%1 to %2 coins").arg(least).arg(most);
                      },
                      {table, level.table.empty() ? 1 : stored(level).toInt()});
        }
        label->setText(text);
    };
    refresh();
    refresh_.push_back(refresh);
    return label;
}

bool FormPanel::add_component(int type, const std::string& table, const RowValues& values) {
    const qlonglong object = key_;
    return editor_.run("Add to object", [&](Batch& b) {
        const auto columns = db_.column_names(table);
        const qlonglong id = db_.first("SELECT COALESCE(MAX(id),0)+1 FROM " + DbManager::quoted(table) + ";").toLongLong();
        RowValues row{{"id", id}};
        for (const auto& v : values)
            if (std::find(columns.begin(), columns.end(), v.first) != columns.end()) row.push_back(v);
        b.insert(table, row);
        const Component now = component_of(db_, object, type);  // one that leads nowhere
        if (now.registry) b.set("ComponentsRegistry", now.registry, "component_id", id);
        else b.insert("ComponentsRegistry", {{"id", object}, {"component_type", type}, {"component_id", id}});
    });
}

bool FormPanel::add_combat() {
    return add_component(60, "BaseCombatAIComponent",
                         {{"behaviorType", 1}, {"combatRoundLength", 4.0}, {"combatRole", 5}, {"minRoundLength", 3.0}, {"maxRoundLength", 5.0}, {"tetherSpeed", 4.0},
                          {"pursuitSpeed", 2.0}, {"combatStartDelay", 1.5}, {"softTetherRadius", 75.0}, {"hardTetherRadius", 101.0}, {"spawnTimer", 1.0},
                          {"tetherEffectID", 6270}, {"ignoreMediator", 1}, {"aggroRadius", 25.0}, {"ignoreStatReset", 0}, {"ignoreParent", 0}});
}

bool FormPanel::add_wander() {
    return add_component(31, "MovementAIComponent", {{"MovementType", "Wander"}, {"WanderChance", 90.0}, {"WanderDelayMin", 3.0}, {"WanderDelayMax", 6.0},
                                                     {"WanderSpeed", 0.5}, {"WanderRadius", 8.0}});
}

// ---- item sets --------------------------------------------------------------

std::vector<qlonglong> FormPanel::pieces() const {
    std::vector<qlonglong> out;
    static const QRegularExpression separators("[,\\s]+");
    for (const QString& id : db_.first("SELECT itemIDs FROM ItemSets WHERE setID=? LIMIT 1;", {key_}).toString().split(separators, Qt::SkipEmptyParts))
        out.push_back(id.toLongLong());
    return out;
}

static QString slot_of(DbManager& db, qlonglong item) {
    return db.first("SELECT i.equipLocation FROM ComponentsRegistry c JOIN ItemComponent i ON i.id=c.component_id WHERE c.id=? AND +c.component_type=11 LIMIT 1;", {item}).toString();
}

std::vector<qlonglong> FormPanel::outfit() const {
    std::vector<qlonglong> out;
    if (kind_ != "ItemSets") return out;
    QStringList slots_taken;
    for (qlonglong item : pieces()) {
        const QString where = slot_of(db_, item);
        if (where.isEmpty() || slots_taken.contains(where)) continue;
        slots_taken << where;
        out.push_back(item);
    }
    return out;
}

void FormPanel::build_set() {
    const auto row = rowid_of("ItemSets", "setID", key_);
    if (!row) return;
    auto at = [&](const std::string& column) { return Place{"ItemSets", *row, column}; };
    auto* form = group("Item set");
    add(form, "Name", text(phrase_kind("ItemSets", "kitName"), key_));
    add(form, "Faction", choice(at("kitType"), {{1, "Sentinels"}, {2, "Assembly"}, {3, "Paradox"}, {4, "Venture League"}, {5, "Others"}, {0, "Ninjago"}}));
    add(form, "Rank", choice(at("kitRank"), {{0, "none"}, {1, "1"}, {2, "2"}, {3, "3"}}));
    add(form, "Icon", icon(at("kitImage")));
    add(form, "Only with feature", suggestions(at("gate_version")));

    form = group("Pieces");
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({"Item", "Worn on", "Number"});
    tree->setRootIsDecorated(false);
    tree->setFixedHeight(200);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit open_record("Objects", item->data(2, Qt::DisplayRole).toLongLong()); });
    auto refresh = [=, this] {
        tree->clear();
        for (qlonglong id : pieces()) {
            const bool there = rowid_of("Objects", "id", id).has_value();
            auto* item = new QTreeWidgetItem(tree, {there ? names_.name("Objects", id) : "not in this database", slot_of(db_, id)});
            item->setData(2, Qt::DisplayRole, id);
            if (!there) item->setForeground(0, Qt::gray);
        }
    };
    refresh();
    refresh_.push_back(refresh);
    form->addRow(tree);
    form->addRow(row_of({button("Add item…", [this] { if (const auto id = pick(this, names_, "Objects", "id")) add_piece(*id); }),
                         button("Remove", [this, tree] { if (auto* item = tree->currentItem()) remove_piece(item->data(2, Qt::DisplayRole).toLongLong()); }),
                         new QLabel("Several pieces for one slot: any of them counts.")}));

    for (int n = 2; n <= 6; ++n) {
        form = group(QString("Bonus with %1 pieces").arg(n));
        const qlonglong skills = stored(at("skillSetWith" + std::to_string(n))).toLongLong();
        if (skills > 0) {
            QStringList others;
            db_.query("SELECT setID FROM ItemSets WHERE setID<>? AND ? IN (skillSetWith2, skillSetWith3, skillSetWith4, skillSetWith5, skillSetWith6);", [&](sqlite3_stmt* s) {
                const qlonglong set = sqlite3_column_int64(s, 0);
                others << QString("%1 %2").arg(set).arg(names_.name("ItemSets", set));
            }, {key_, skills});
            if (!others.isEmpty())
                form->addRow(row_of({new QLabel("Also the bonus of " + others.join(", ") + ": an edit here changes that too."), button("Give this one its own copy", [this, n] { own_bonus(n); })}));
            for (int64_t skill : rowids_of("ItemSetSkills", "SkillSetID", skills)) {
                auto* what = new QLabel;  // "+2 AP"
                what->setWordWrap(true);
                what->setStyleSheet("color: gray;");
                auto tell = [=, this] {
                    const qlonglong id = stored({"ItemSetSkills", skill, "SkillID"}).toLongLong();
                    what->setText(names_.phrase(QString("SkillBehavior_%1_descriptionUI").arg(id)).simplified());
                    what->setVisible(!what->text().isEmpty());
                };
                tell();
                refresh_.push_back(tell);
                auto* one = row_of({reference({"ItemSetSkills", skill, "SkillID"}, "SkillBehavior", "skillID"),
                                    button("Remove", [this, skill] { editor_.remove("ItemSetSkills", {skill}); })});
                static_cast<QHBoxLayout*>(one->layout())->setStretch(0, 1);
                form->addRow(one);
                form->addRow(what);
            }
        }
        form->addRow(button("Add skill…", [this, n] {
            if (const auto skill = pick(this, names_, "SkillBehavior", "skillID")) add_bonus(n, *skill);
        }));
    }
    auto* note = new QLabel("Bonuses add up: with four pieces a player has those for two, three and four.");
    note->setWordWrap(true);
    page_->layout()->addWidget(note);
}

bool FormPanel::add_piece(qlonglong item) {
    const auto row = rowid_of("ItemSets", "setID", key_);
    auto all = pieces();
    if (!row || std::find(all.begin(), all.end(), item) != all.end()) return false;
    const QString now = stored({"ItemSets", *row, "itemIDs"}).toString().trimmed();
    return editor_.set("ItemSets", *row, "itemIDs", now.isEmpty() ? QString::number(item) : now + ", " + QString::number(item));
}

bool FormPanel::remove_piece(qlonglong item) {
    const auto row = rowid_of("ItemSets", "setID", key_);
    if (!row) return false;
    QStringList left;
    bool found = false;
    for (qlonglong id : pieces()) {
        if (id == item) found = true;
        else left << QString::number(id);
    }
    return found && editor_.set("ItemSets", *row, "itemIDs", left.join(", "));
}

bool FormPanel::add_bonus(int pieces, qlonglong skill) {
    const auto row = rowid_of("ItemSets", "setID", key_);
    const std::string column = "skillSetWith" + std::to_string(pieces);
    if (!row || pieces < 2 || pieces > 6) return false;
    return editor_.run("Add set bonus", [&](Batch& b) {
        qlonglong set = stored({"ItemSets", *row, column}).toLongLong();
        if (set <= 0) {
            set = db_.first("SELECT COALESCE(MAX(SkillSetID),0)+1 FROM ItemSetSkills;").toLongLong();
            b.set("ItemSets", *row, column, set);
        }
        b.insert("ItemSetSkills", {{"SkillSetID", set}, {"SkillID", skill}, {"SkillCastType", 1}});
    });
}

bool FormPanel::own_bonus(int pieces) {
    const auto row = rowid_of("ItemSets", "setID", key_);
    const std::string column = "skillSetWith" + std::to_string(pieces);
    const qlonglong old = row ? stored({"ItemSets", *row, column}).toLongLong() : 0;
    if (old <= 0) return false;
    return editor_.run("Own set bonus", [&](Batch& b) {
        const qlonglong set = db_.first("SELECT MAX(SkillSetID)+1 FROM ItemSetSkills;").toLongLong();
        for (int64_t skill : rowids_of("ItemSetSkills", "SkillSetID", old)) b.duplicate("ItemSetSkills", skill, {{"SkillSetID", set}});
        b.set("ItemSets", *row, column, set);
    });
}

// ---- activities -------------------------------------------------------------

void FormPanel::build_activity() {
    const auto row = rowid_of("Activities", "ActivityID", key_);
    if (!row) return;
    auto at = [&](const char* column) { return Place{"Activities", *row, column}; };
    auto range = [&](const char* a, const char* b) { return row_of({new QLabel("from"), line(at(a)), new QLabel("to"), line(at(b))}); };
    constexpr int kRace = 1;
    const bool race = stored(at("leaderboardType")).isValid() && stored(at("leaderboardType")).toInt() == kRace;

    auto* form = group("Activity");
    add(form, "Name", text(phrase_kind("Activities", "ActivityName"), key_));
    add(form, "Leaderboard", choice(at("leaderboardType"), {{QVariant(), "none"}, {0, "Shooting gallery"}, {kRace, "Car race"}, {2, "Monument race"}, {3, "Foot race"},
                                                             {5, "Survival"}, {6, "Survival, Nimbus Station"}, {7, "Donations"}}));
    add(form, "In a zone of its own", reference(at("instanceMapID"), "ZoneTable", "zoneID"));
    add(form, "Only with feature", suggestions(at("gate_version")));
    add(form, "", row_of({flag(at("showUIRewards"), "Shows the rewards at the end"), flag(at("noTeamLootOnDeath"), "Drops are for one player, not the team")}));

    form = group("Players");
    add(form, "Teams", range("minTeams", "maxTeams"));
    add(form, "Players in a team", range("minTeamSize", "maxTeamSize"));
    add(form, "Waits for others", row_of({line(at("waitTime")), new QLabel("ms, then starts after"), line(at("startDelay")), new QLabel("ms")}));
    auto* cost = row_of({reference(at("optionalCostLOT"), "Objects", "id"), new QLabel("×"), line(at("optionalCostCount"))});
    static_cast<QHBoxLayout*>(cost->layout())->setStretch(0, 1);
    add(form, "Costs", cost);

    std::vector<int64_t> rewards;
    db_.query("SELECT rowid FROM ActivityRewards WHERE objectTemplate=? ORDER BY activityRating, rowid;", [&](sqlite3_stmt* s) { rewards.push_back(sqlite3_column_int64(s, 0)); }, {key_});
    form = group("Rewards");
    auto* rule = new QLabel(race ? "The score of a race is the number of players times ten, plus the place: 42 is the second of four."
                                 : "A player gets the reward with the highest score that is not above their own.");
    rule->setWordWrap(true);
    form->addRow(rule);
    for (int64_t reward : rewards) {
        auto part = [&](const char* column) { return Place{"ActivityRewards", reward, column}; };
        auto* score = line(part("activityRating"), "ActivityRewards.activityRating");
        auto* matrix = line(part("LootMatrixIndex"), "Which items: see Loot & Vendors");
        auto* money = line(part("CurrencyIndex"), "CurrencyTable.currencyIndex");
        for (QWidget* w : {score, matrix, money}) w->setFixedWidth(70);
        auto* means = new QLabel;
        if (race) {
            auto tell = [=, this] {
                const int n = stored({"ActivityRewards", reward, "activityRating"}).toInt();
                means->setText(n > 10 && n % 10 >= 1 && n % 10 <= n / 10 ? QString("%1 of %2").arg(n % 10).arg(n / 10) : "");
            };
            tell();
            refresh_.push_back(tell);
        }
        auto* one = row_of({new QLabel(race ? "Score" : "From score"), score, means, new QLabel("loot matrix"), matrix, new QLabel("coins"), money,
                            coins(part("CurrencyIndex"), {}), button("Remove", [this, reward] { editor_.remove("ActivityRewards", {reward}); })});
        static_cast<QHBoxLayout*>(one->layout())->setStretch(7, 1);
        form->addRow(one);
        form->addRow(best_items(part("LootMatrixIndex")));
    }
    form->addRow(button("Add reward", [this] { add_reward(); }));

    std::vector<std::string> texts;
    if (db_.has_table("ActivityText"))
        db_.query("SELECT type FROM ActivityText WHERE activityID=? ORDER BY length(type), type;", [&](sqlite3_stmt* s) { texts.push_back(db_.text(s, 0).toStdString()); }, {key_});
    if (!texts.empty()) {
        form = group("Texts");
        for (const std::string& type : texts) {
            // PhraseKind keeps pointers; the game has only a few such types.
            static std::map<std::string, std::string> suffixes;
            const std::string& suffix = suffixes.try_emplace(type, type + "_text").first->second;
            add(form, QString::fromStdString(type), text({"ActivityText", suffix.c_str(), "", true}, key_));
        }
    }

    form = group("Used by");
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({"Object", "As", "Number"});
    tree->setRootIsDecorated(false);
    tree->setFixedHeight(130);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit open_record("Objects", item->data(2, Qt::DisplayRole).toLongLong()); });
    auto use = [&](qlonglong object, const QString& as) {
        auto* item = new QTreeWidgetItem(tree, {names_.name("Objects", object), as});
        item->setData(2, Qt::DisplayRole, object);
    };
    // The component types whose component_id is an activity
    db_.query("SELECT id, component_type FROM ComponentsRegistry WHERE component_type IN (19,39,71,103) AND component_id=? ORDER BY id;", [&](sqlite3_stmt* s) {
        const ComponentType* type = component_type(sqlite3_column_int(s, 1));
        use(sqlite3_column_int64(s, 0), type ? type->name : "");
    }, {key_});
    db_.query("SELECT c.id FROM ComponentsRegistry c JOIN RebuildComponent r ON r.id=c.component_id WHERE c.component_type=48 AND r.activityID=? ORDER BY c.id;",
              [&](sqlite3_stmt* s) { use(sqlite3_column_int64(s, 0), "Quick Build"); }, {key_});
    form->addRow(tree->topLevelItemCount() ? static_cast<QWidget*>(tree) : new QLabel("No object. A zone's own control object can still use it."));
    if (!tree->topLevelItemCount()) delete tree;
}

QWidget* FormPanel::best_items(const Place& matrix) {
    auto* label = new QLabel;
    label->setWordWrap(true);
    label->setStyleSheet("color: gray;");
    auto refresh = [=, this] {
        const qlonglong index = stored(matrix).toLongLong();
        const auto items = index > 0 ? contents_of(db_, index) : std::vector<std::pair<qlonglong, double>>();
        QStringList best;
        for (const auto& [lot, chance] : items) {
            if (best.size() == 5) {
                best << QString("and %1 more").arg(items.size() - 5);
                break;
            }
            best << names_.name("Objects", lot) + " " + chance_text(chance);
        }
        label->setText(best.isEmpty() && index > 0 ? "no items" : best.join("  ·  "));
        label->setVisible(!label->text().isEmpty());
    };
    refresh();
    refresh_.push_back(refresh);
    return label;
}

bool FormPanel::add_reward() {
    const qlonglong activity = key_;
    return editor_.run("Add reward", [&](Batch& b) {
        const qlonglong index = db_.first("SELECT COALESCE(MAX(ActivityRewardIndex),0)+1 FROM ActivityRewards;").toLongLong();
        const QVariant last = db_.first("SELECT rowid FROM ActivityRewards WHERE objectTemplate=? ORDER BY activityRating DESC, rowid DESC LIMIT 1;", {activity});
        if (last.isValid()) {
            const int score = stored({"ActivityRewards", last.toLongLong(), "activityRating"}).toInt();
            b.duplicate("ActivityRewards", last.toLongLong(), {{"ActivityRewardIndex", index}, {"activityRating", score + 1}});
        } else {
            b.insert("ActivityRewards", {{"objectTemplate", activity}, {"ActivityRewardIndex", index}, {"activityRating", 1}, {"ChallengeRating", 1}});
        }
    });
}

// ---- properties -------------------------------------------------------------

void FormPanel::build_property() {
    const auto row = rowid_of("PropertyTemplate", "id", key_);
    if (!row) return;
    auto at = [&](const char* column) { return Place{"PropertyTemplate", *row, column}; };
    const qlonglong zone = stored(at("mapID")).toLongLong();

    auto* form = group("Property");
    add(form, "Name", text(phrase_kind("PropertyTemplate", "name"), key_));
    add(form, "Description", text(phrase_kind("PropertyTemplate", "description"), key_));
    add(form, "Its zone", reference(at("mapID"), "ZoneTable", "zoneID"));
    add(form, "Sold in", reference(at("vendorMapID"), "ZoneTable", "zoneID"));
    add(form, "Name of its path", suggestions(at("spawnName")));
    add(form, "Kind", choice(at("type"), {{0, "Property"}, {1, "Prize"}, {2, "LUP"}, {3, "Headspace"}}));
    add(form, "How many of one player", line(at("cloneLimit"), "PropertyTemplate.cloneLimit"));
    add(form, "Only with feature", suggestions(at("gate_version")));
    if (const int others = db_.first("SELECT COUNT(*)-1 FROM PropertyTemplate WHERE mapID=?;", {zone}).toInt(); others > 0) {
        auto* note = new QLabel(QString("%1 other properties are in the same zone.").arg(others));
        note->setStyleSheet("color: gray;");
        form->addRow("", note);
    }

    form = group("Rent");
    add(form, "Price in coins", line(at("minimumPrice"), "0: free"));
    add(form, "For", row_of({line(at("rentDuration")), choice(at("durationType"), {{0, "forever"}, {1, "seconds"}, {2, "minutes"}, {3, "hours"}, {4, "days"}, {5, "weeks"}, {6, "months"}, {7, "years"}})}));
    auto* months = new QLabel("The live game used only forever and months. The other units follow from their order and from test properties. The game's panels call it a month whatever is chosen.");
    months->setStyleSheet("color: gray;");
    months->setWordWrap(true);
    form->addRow("", months);
    // The client's own list, with the titles of its property plaque
    Choices needs{{0, "nothing"}};
    static const std::pair<qlonglong, const char*> titles[] = {{268, "Builder"}, {270, "Craftsman"}, {271, "Senior Builder"}, {272, "Journeyman"}, {273, "Master Builder"},
                                                               {274, "Architect"}, {275, "Senior Architect"}, {276, "Master Architect"}, {278, "Visionary"}, {279, "Exemplar"}};
    int number = 0;
    for (const auto& [mission, title] : titles)
        needs.emplace_back(++number, QString("%1 (achievement %2%3)").arg(title).arg(mission).arg(rowid_of("Missions", "id", mission) ? "" : ", not in this database"));
    add(form, "Needs", choice(at("achievementRequired"), needs));
    add(form, "Reputation per minute", line(at("reputationPerMinute")));

    form = group("Building area");
    add(form, "Area", choice(at("sizecode"), {{0, "Within the outline"}, {1, "The whole zone"}, {2, "Within the outline (rectangle)"}}));
    add(form, "Height", line(at("maxBuildHeight"), "From the lowest corner of the outline for models, from the highest one for building with bricks"));
    auto* map = new OutlineView;
    auto* size = new QLabel;
    size->setStyleSheet("color: gray;");
    size->setWordWrap(true);
    auto refresh = [=, this] {
        map->show_path(stored({"PropertyTemplate", *row, "path"}).toString());
        const Outline& o = map->outline();
        QStringList out;
        if (o.corners.size() >= 3) {
            const auto [low, high] = std::minmax_element(o.heights.begin(), o.heights.end());
            out << QString("%1 square units").arg(qRound(o.area())) << (*high - *low < 0.05 ? QString("ground at %1").arg(*low) : QString("ground from %1 to %2").arg(*low).arg(*high));
            // Never below the highest corner; 0 or less adds nothing
            const double up = std::max(stored({"PropertyTemplate", *row, "maxBuildHeight"}).toDouble(), 0.0);
            out << QString("models up to %1").arg(std::max(*low + up, *high));
        }
        if (!o.whole) out << "the path is not three numbers for every corner";
        size->setText(out.join(", "));
        size->setVisible(!out.isEmpty());
        map->setVisible(!o.corners.isEmpty());
    };
    refresh();
    refresh_.push_back(refresh);
    form->addRow(map);
    form->addRow(size);
    add(form, "Path", line(at("path"), "x y z of every corner"));

    form = group("In the zone that sells it");
    add(form, "Place", row_of({new QLabel("x"), line(at("zoneX")), new QLabel("y"), line(at("zoneY")), new QLabel("z"), line(at("zoneZ"))}));

    form = group("Ways in");
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({"Object", "As", "Number"});
    tree->setRootIsDecorated(false);
    tree->setFixedHeight(110);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit open_record("Objects", item->data(2, Qt::DisplayRole).toLongLong()); });
    auto way = [&](const char* sql, const QString& as) {
        db_.query(sql, [&](sqlite3_stmt* s) {
            const qlonglong object = sqlite3_column_int64(s, 0);
            auto* item = new QTreeWidgetItem(tree, {names_.name("Objects", object), as});
            item->setData(2, Qt::DisplayRole, object);
        }, {zone});
    };
    way("SELECT c.id FROM ComponentsRegistry c JOIN PropertyEntranceComponent e ON e.id=c.component_id WHERE c.component_type=43 AND e.mapID=? ORDER BY c.id;", "Property entrance");
    way("SELECT c.id FROM ComponentsRegistry c JOIN RocketLaunchpadControlComponent r ON r.id=c.component_id WHERE c.component_type=67 AND r.targetZone=?"
        " AND c.id NOT IN (SELECT id FROM ComponentsRegistry WHERE component_type=43) ORDER BY c.id;", "Launch pad");
    if (tree->topLevelItemCount()) {
        form->addRow(tree);
    } else {
        delete tree;
        form->addRow(new QLabel("No entrance and no launch pad leads to its zone."));
    }
}

// ---- zones ------------------------------------------------------------------

void FormPanel::build_zone() {
    const auto row = rowid_of("ZoneTable", "zoneID", key_);
    if (!row) return;
    auto at = [&](const char* column) { return Place{"ZoneTable", *row, column}; };
    auto note = [&](QFormLayout* form, const QString& text) {
        auto* label = new QLabel(text);
        label->setStyleSheet("color: gray;");
        label->setWordWrap(true);
        form->addRow("", label);
        return label;
    };

    auto* form = group("Zone");
    add(form, "Name", text(phrase_kind("ZoneTable", "DisplayDescription"), key_));
    add(form, "Summary", text(phrase_kind("ZoneTable", "summary"), key_));
    add(form, "File", line(at("zoneName"), "The .luz file, from res/maps"));
    add(form, "Picture", suggestions(at("thumbnail")));
    note(form, "The picture and the summary show in the list of an entrance that leads to several zones.");
    add(form, "Only with feature", suggestions(at("gate_version")));

    form = group("Players");
    add(form, "How many", row_of({new QLabel("up to"), line(at("population_soft_cap"), "A server opens another one of the zone from here"), new QLabel("at most"), line(at("population_hard_cap"))}));
    add(form, "", row_of({flag(at("petsAllowed"), "Pets allowed"), flag(at("mountsAllowed"), "Mounts allowed"), flag(at("PlayerLoseCoinsOnDeath"), "Coins are lost when smashed"),
                          flag(at("disableSaveLoc"), "Place is not saved")}));
    add(form, "Team members count within", line(at("teamRadius"), "For loot and missions. Not set or 0: 250. Below 0: anywhere in the zone"));

    form = group("Its script");
    add(form, "Control object", reference(at("zoneControlTemplate"), "Objects", "id"));
    add(form, "Script", reference(at("scriptID"), "ScriptComponent", "id"));
    auto* unused = note(form, "");
    auto warn = [=, this] {
        const qlonglong object = stored({"ZoneTable", *row, "zoneControlTemplate"}).toLongLong(), script = stored({"ZoneTable", *row, "scriptID"}).toLongLong();
        const bool other = object > 0 && object != 2365;
        unused->setText(other && script > 0 ? "The game does not use this script: with a control object of its own, a zone takes the script of that object."
                        : other             ? "The script is the one of the control object."
                                            : "Without a control object of its own, a zone has object 2365 with this script.");
    };
    warn();
    refresh_.push_back(warn);

    form = group("Physics and view");
    const Choices steps{{QVariant(), "not set"}, {"high", "high: 60 steps a second"}, {"medium", "medium: 30 steps a second"}, {"low", "low: 15 steps a second"}};
    add(form, "Physics in the game", choice(at("clientPhysicsFramerate"), steps));
    add(form, "Physics on the server", choice(at("serverPhysicsFramerate"), {{QVariant(), "not set"}, {"high", "high"}, {"medium", "medium"}, {"low", "low"}}));
    add(form, "Objects are sent", row_of({new QLabel("within"), line(at("ghostdistance_min")), new QLabel("and dropped beyond"), line(at("ghostdistance"))}));
    note(form, "Only a server uses these two distances.");
    add(form, "Bricks of what is smashed", row_of({new QLabel("all up to"), line(at("smashableMinDistance"), "Not set: 15"), new QLabel("fewest from"), line(at("smashableMaxDistance"), "Not set: 125")}));
    add(form, "Size on the minimap", row_of({line(at("widthInChunks"), "Not set: 10"), new QLabel("x"), line(at("heightInChunks"), "Not set: 10"), new QLabel("chunks")}));
    add(form, "Audio mixer program", suggestions(at("mixerProgram")));

    if (db_.has_table("ZoneSummary")) {
        form = group("On its summary");
        for (int64_t r : rowids_of("ZoneSummary", "zoneID", key_)) {
            auto* one = row_of({choice({"ZoneSummary", r, "type"}, {{0, "Imagination bricks"}, {1, "Flags or the like"}, {2, "Pets"}}),
                                reference({"ZoneSummary", r, "value"}, "Missions", "id"), button("Remove", [this, r] { editor_.remove("ZoneSummary", {r}); })});
            static_cast<QHBoxLayout*>(one->layout())->setStretch(1, 1);
            form->addRow(one);
        }
        form->addRow(button("Add an achievement", [this] { add_summary(); }));
    }

    if (db_.has_table("ZoneLoadingTips")) {
        form = group("While it loads");
        const auto tips = rowids_of("ZoneLoadingTips", "zoneid", key_);
        const int general = db_.first("SELECT COUNT(*) FROM ZoneLoadingTips WHERE COALESCE(zoneid,0) IN (0,-1);").toInt();
        note(form, tips.empty() ? QString("It has no pictures of its own, so the game shows the %1 general ones.").arg(general)
                                : QString("The game shows these instead of the %1 general ones, one a minute: by chance, more often those with more weight, and none twice until all were shown.").arg(general));
        const QString res = res_folder(db_.path());
        for (int64_t r : tips) {
            const qlonglong id = stored({"ZoneLoadingTips", r, "id"}).toLongLong();
            auto* picture = new QLabel;
            picture->setFixedSize(150, 100);
            picture->setAlignment(Qt::AlignCenter);
            auto show = [=, this] {
                const QString file = client_file(res, stored({"ZoneLoadingTips", r, "imagelocation"}).toString());
                if (picture->property("file").isValid() && picture->property("file").toString() == file) return;
                picture->setProperty("file", file);
                const QImage image = file.isEmpty() ? QImage() : read_dds(file);
                if (image.isNull()) picture->setText(res.isEmpty() ? "" : "no such picture");
                else picture->setPixmap(QPixmap::fromImage(image.scaled(picture->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
            };
            show();
            refresh_.push_back(show);
            auto* fields = new QWidget;
            auto* tip = new QFormLayout(fields);
            tip->setContentsMargins(0, 0, 0, 0);
            add(tip, "Picture", line({"ZoneLoadingTips", r, "imagelocation"}, "A .dds file, from res"));
            for (const char* part : {"title", "tip1", "tip2"}) {
                const PhraseKind& kind = phrase_kind("ZoneLoadingTips", part);
                add(tip, kind.label, text(kind, id));
            }
            add(tip, "Weight", row_of({line({"ZoneLoadingTips", r, "weight"}), new QLabel("with feature"), suggestions({"ZoneLoadingTips", r, "gate_version"}),
                                       button("Remove", [this, r] { editor_.remove("ZoneLoadingTips", {r}); })}));
            auto* one = row_of({picture, fields});
            static_cast<QHBoxLayout*>(one->layout())->setStretch(1, 1);
            form->addRow(one);
        }
        form->addRow(button("Add a picture", [this] { add_loading_tip(); }));
    }
}

bool FormPanel::add_summary() {
    return editor_.run("Add to the summary", [&](Batch& b) {
        const qlonglong id = db_.first("SELECT COALESCE(MAX(_uniqueID),0)+1 FROM ZoneSummary;").toLongLong();
        const qlonglong type = db_.first("SELECT COALESCE(MAX(type)+1,0) FROM ZoneSummary WHERE zoneID=?;", {key_}).toLongLong();
        b.insert("ZoneSummary", {{"zoneID", key_}, {"type", std::min(type, qlonglong(2))}, {"value", -1}, {"_uniqueID", id}});
    });
}

bool FormPanel::add_loading_tip() {
    return editor_.run("Add loading picture", [&](Batch& b) {
        const qlonglong id = db_.first("SELECT COALESCE(MAX(id),0)+1 FROM ZoneLoadingTips;").toLongLong();
        b.insert("ZoneLoadingTips", {{"id", id}, {"zoneid", key_}, {"localize", 1}, {"locStatus", 2}, {"weight", 1}});
    });
}

// ---- racing -----------------------------------------------------------------

// VehicleStatMap: what one point on a car part adds to the car, "600 fEngineTorque"
static QString one_point(DbManager& db, const QString& stat) {
    QStringList out;
    if (db.has_table("VehicleStatMap"))
        db.query("SELECT HavokStat, HavokChangePerModuleStat FROM VehicleStatMap WHERE ModuleStat=? ORDER BY rowid;", [&](sqlite3_stmt* s) {
            const double by = sqlite3_column_double(s, 1);
            out << QString("%1 %2%3").arg(db.text(s, 0), by > 0 ? "+" : "", QString::number(by, 'g', 4));
        }, {stat});
    return out.join(", ");
}

void FormPanel::build_car_part(int64_t registry, qlonglong id, int users) {
    const auto row = rowid_of("RacingModuleComponent", "id", id);
    if (!row) return;
    auto* form = group("Car part");
    share_note(form, registry, users);
    for (const auto& [column, stat, label] : {std::tuple("topSpeed", "TopSpeed", "Top speed"), {"acceleration", "Acceleration", "Acceleration"}, {"handling", "Handling", "Handling"},
                                              {"stability", "Stability", "Stability"}, {"imagination", "Imagination", "Imagination"}}) {
        auto* value = line({"RacingModuleComponent", *row, column});
        value->setFixedWidth(70);
        auto* does = new QLabel("each point: " + one_point(db_, stat));
        does->setWordWrap(true);
        does->setStyleSheet("color: gray;");
        auto* one = row_of({value, does});
        static_cast<QHBoxLayout*>(one->layout())->setStretch(1, 1);
        add(form, label, one);
    }
}

void FormPanel::build_vehicle() {
    Component car = component_of(db_, key_, 30);
    if (car.id <= 0) car = component_of(db_, key_, 46);
    const auto row = car.id > 0 ? rowid_of("VehiclePhysics", "id", car.id) : std::nullopt;
    if (!row) return;
    auto at = [&](const char* column) { return Place{"VehiclePhysics", *row, column}; };
    auto pair = [&](const QString& a, QWidget* x, const QString& b, QWidget* y) { return row_of({new QLabel(a), x, new QLabel(b), y}); };
    auto* form = group("How it drives");
    share_note(form, car.registry, car.users);
    form->addRow(new QLabel("Before its parts are added; the rest is under All columns."));
    add(form, "Top speed", line(at("fMaxSpeed")));
    add(form, "Engine", pair("torque", line(at("fEngineTorque")), "mass", line(at("fMass"))));
    add(form, "Steering", pair("most, in degrees", line(at("fSteeringMaxAngle")), "how fast it turns", line(at("fInputTurnSpeed"))));
    add(form, "Boost", pair("speed x", line(at("fBoostTopSpeed")), "imagination a second", line(at("fBoostCostPerSecond"))));
    add(form, "Imagination tank", line(at("fImaginationTankSize")));
    add(form, "Wrecks", pair("from speed", line(at("fWreckSpeedBase")), "and angle", line(at("fWreckMinAngle"))));
}

} // namespace resource_manager
