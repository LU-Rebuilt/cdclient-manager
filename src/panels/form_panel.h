#pragma once
// form_panel.h — missions, items, item sets, activities, properties, zones and what can be smashed (enemies first of all) as forms: the fields people work with, grouped and named,
// with lists of names instead of numbers. "All columns" beside it has everything else.

#include "core/editor.h"
#include "core/relations.h"

#include <QFormLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QScrollArea>
#include <functional>

namespace resource_manager {

// MissionTasks.taskType, by what the tasks of 1.10.64 say and what their columns hold.
struct TaskType {
    int type;
    const char* name;
    // What the columns hold: a table, "" = a number or text, nullptr = not used
    const char *target, *group, *param;
    const char *target_label, *group_label, *count_label, *param_label;
};
const std::vector<TaskType>& task_types();

class FormPanel : public QScrollArea {
    Q_OBJECT
public:
    FormPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    // Whether there is a form for this record.
    bool can_show(const std::string& kind_table, qlonglong key) const;
    void show_record(const std::string& kind_table, qlonglong key);
    void clear();

    // Missions
    bool add_task(int type);
    bool add_giver(qlonglong object);  // the object offers and accepts the mission
    // Items
    bool add_skill(qlonglong skill);
    // Enemies: a component they lack, with a row like that of most enemies
    bool add_combat();
    bool add_wander();
    // Shops
    bool own_goods();  // a list no other shop has
    bool add_good(qlonglong item);
    // Item sets
    bool add_piece(qlonglong item);
    bool remove_piece(qlonglong item);
    bool add_bonus(int pieces, qlonglong skill);  // pieces: 2 to 6
    bool own_bonus(int pieces);                   // a copy of one that other sets have too
    // Activities
    bool add_reward();  // like the one with the highest score, one point above it
    // Zones
    bool add_summary();      // one more line of its summary
    bool add_loading_tip();  // a loading picture of its own
    // The set worn: the first piece for every slot
    std::vector<qlonglong> outfit() const;

signals:
    void open_record(const std::string& kind_table, qlonglong key);
    void separate_component(int64_t registry_rowid);
    void try_loot(qlonglong object);

private:
    struct Place { std::string table; int64_t rowid = 0; std::string column; };
    using Choices = std::vector<std::pair<QVariant, QString>>;

    void build();
    void build_mission();
    void build_item();
    void build_enemy();
    void build_set();
    void build_activity();
    void build_property();
    void build_zone();
    void build_car_part(int64_t registry, qlonglong id, int users);
    void build_vehicle();
    void build_shop();
    QWidget* best_items(const Place& matrix);
    std::vector<qlonglong> pieces() const;
    void share_note(QFormLayout* form, int64_t registry, int users);
    QWidget* faction(const Place& p);
    QWidget* skill_shares();
    QWidget* drops(const Place& matrix);
    QWidget* coins(const Place& index, const Place& level);
    bool add_component(int type, const std::string& table, const RowValues& values);
    std::string layout_of_rows() const;  // when it changes, the form is built again

    QFormLayout* group(const QString& title);
    void add(QFormLayout* form, const QString& label, QWidget* field);
    QVariant stored(const Place& p) const;
    void store(const Place& p, const QVariant& value);

    QWidget* line(const Place& p, const QString& tip = {});
    QWidget* flag(const Place& p, const QString& text);
    QWidget* choice(const Place& p, const Choices& choices);
    QWidget* suggestions(const Place& p);  // text, with the values other rows have
    QWidget* reference(const Place& p, const std::string& table, const std::string& key);
    QWidget* icon(const Place& p);  // a reference to Icons, with its picture
    QWidget* id_list(const Place& p, const std::string& table);  // "1, 2, 3" with their names
    QWidget* text(const PhraseKind& kind, qlonglong key);
    QWidget* button(const QString& text, std::function<void()> action);
    QWidget* row_of(std::initializer_list<QWidget*> widgets);

    std::optional<int64_t> rowid_of(const std::string& table, const std::string& column, qlonglong key) const;
    std::vector<int64_t> rowids_of(const std::string& table, const std::string& column, qlonglong key) const;

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    std::string kind_;
    qlonglong key_ = -1;
    std::string built_;
    QWidget* page_ = nullptr;
    std::vector<std::function<void()>> refresh_;  // show what is stored now
};

} // namespace resource_manager
