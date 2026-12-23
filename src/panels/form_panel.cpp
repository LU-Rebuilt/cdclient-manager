#include "form_panel.h"
#include "picker.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>

namespace cdclient_manager {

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
    if (kind_table != "Objects" || !rowid_of("Objects", "id", key)) return false;
    const Component item = component_of(db_, key, 11);
    return item.id > 0 && rowid_of("ItemComponent", "id", item.id);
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
    } else {
        for (int type : {2, 11}) {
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
    else build_item();
    static_cast<QVBoxLayout*>(page_->layout())->addStretch();
    built_ = layout_of_rows();
    setWidget(page_);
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
        if (edit->text() != DbManager::display(v)) edit->setText(DbManager::display(v));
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
    add(form, "Icon", reference(at("missionIconID"), "Icons", "IconID"));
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
        add(form, "Icon", reference(part("IconID"), "Icons", "IconID"));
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
    if (!rowid_of("MissionText", "id", key_))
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

// ---- items ------------------------------------------------------------------

void FormPanel::build_item() {
    const auto object = rowid_of("Objects", "id", key_);
    const Component item = component_of(db_, key_, 11), render = component_of(db_, key_, 2);
    const auto row = rowid_of("ItemComponent", "id", item.id);
    if (!object || !row) return;
    auto at = [&](const char* column) { return Place{"ItemComponent", *row, column}; };
    auto shared = [&](QFormLayout* form, const Component& c) {
        if (c.users < 2) return;
        form->addRow(row_of({new QLabel(QString("Shared with %1 other objects: an edit here changes them too.").arg(c.users - 1)),
                             button("Give this one its own copy", [this, c] { emit separate_component(c.registry); })}));
    };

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
        add(form, "Icon", reference({"RenderComponent", *look, "IconID"}, "Icons", "IconID"));
        add(form, "Icon file", line({"RenderComponent", *look, "icon_asset"}));
    }

    form = group("Skills");
    for (int64_t skill : rowids_of("ObjectSkills", "objectTemplate", key_)) {
        auto* one = row_of({reference({"ObjectSkills", skill, "skillID"}, "SkillBehavior", "skillID"),
                            choice({"ObjectSkills", skill, "castOnType"},
                                   {{0, "0: when used"}, {1, "1: while worn"}, {2, "2: when picked up"}, {3, "3: used from the bag"},
                                    {4, "4: used from the bag"}, {5, "5: skill of a faction"}}),
                            button("Remove", [this, skill] { editor_.remove("ObjectSkills", {skill}); })});
        static_cast<QHBoxLayout*>(one->layout())->setStretch(0, 1);
        form->addRow(one);
    }
    form->addRow(button("Add skill…", [this] {
        if (const auto skill = pick(this, names_, "SkillBehavior", "skillID")) add_skill(*skill);
    }));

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
    return editor_.run("Add skill to item", [&](Batch& b) {
        b.insert("ObjectSkills", {{"objectTemplate", object}, {"skillID", skill}, {"castOnType", 0}, {"AICombatWeight", 0}});
        // Nearly every object with skills has the skill component (type 9).
        if (component_of(db_, object, 9).registry == 0)
            b.insert("ComponentsRegistry", {{"id", object}, {"component_type", 9}, {"component_id", 0}});
    });
}

} // namespace cdclient_manager
