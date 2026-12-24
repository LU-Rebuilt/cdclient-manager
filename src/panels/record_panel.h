#pragma once
// record_panel.h — one thing at a time (an object, a mission, a zone …) with its rows from
// every table that describes it, all editable.

#include "core/editor.h"
#include "core/relations.h"

#include "animations_view.h"
#include "chain_view.h"
#include "core/npc.h"
#include "form_panel.h"
#include "preview_view.h"
#include "sources_view.h"
#include "uses_view.h"
#include "zone_view.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTreeWidget>
#include <QWidget>

namespace resource_manager {

class RecordPanel : public QWidget {
    Q_OBJECT
public:
    RecordPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    void reload();
    // kind: the table of the thing, e.g. "Objects".
    void show_record(const std::string& kind_table, qlonglong key);
    // Show it here if it is one of the kinds above, else ask for its row in the tables.
    void open(const std::string& table, qlonglong key);
    static bool shows(const std::string& table);
    qlonglong current() const { return key_; }
    UsesView* uses() const { return uses_; }
    FormPanel* form() const { return form_; }
    // After another locale.xml was loaded.
    void reload_languages();

    // A copy of the open one under a new number, with the rows that belong to it alone.
    // Components are shared with the original unless own_components. Returns whether it worked.
    bool duplicate(qlonglong new_key, bool own_components);
    // A new minifig NPC; it is then shown.
    bool add_npc(const NpcPlan& plan);
    // A component with a new row of its own where the type has a table.
    bool add_component(int type);
    // Give this object its own copy of a component that others use too.
    bool separate_component(int64_t registry_rowid);
    // The lowest number above all used ones.
    qlonglong free_key() const;

signals:
    void status_message(const QString& msg);
    void go_to_row(const std::string& table, int64_t rowid);
    void try_loot(qlonglong object);
    void edit_script(const QString& path);
    void new_script(qlonglong object);

private:
    struct Link { const char *table, *column, *unique_column; };  // rows of `table` with column = key
    struct Kind {
        const char *title, *table, *key;
        std::vector<Link> owned;    // belong to it: copied and deleted with it
        std::vector<Link> related;  // only shown
    };
    static const std::vector<Kind>& kinds();
    const Kind& kind() const { return kinds()[static_cast<size_t>(kind_box_->currentIndex())]; }

    void fill_list();
    void show_current();
    void fill_view();  // the tabs that are only filled when looked at
    void add_section(const QString& title, const std::string& table, const std::string& where,
                     const RowValues& new_row, int64_t registry_rowid = -1);
    std::vector<std::pair<std::string, qlonglong>> texts_of() const;
    void add_texts(const std::vector<std::pair<std::string, qlonglong>>& rows);
    void item_edited(QTreeWidgetItem* item, int column);
    void context_menu(const QPoint& pos);
    void ask_npc();
    void fill_script_menu(QMenu* menu);
    void ask_duplicate();
    void ask_component();
    void remove_record();
    int component_users(int type, qlonglong component_id) const;

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    qlonglong key_ = -1;
    bool filling_ = false;
    int view_ = 0;  // the tab last chosen, for records that have it

    QComboBox* kind_box_;
    QLineEdit* search_;
    QListWidget* list_;
    QLabel* title_;
    QComboBox* language_;
    QTabWidget* views_;
    FormPanel* form_;
    QTreeWidget* tree_;
    SourcesView* sources_;
    ChainView* chain_;
    ZoneView* zone_;
    AnimationsView* animations_;
    ObjectZonesView* stands_;
    UsesView* uses_;
    PreviewView* preview_;       // the tab
    PreviewView* beside_form_;
    QSplitter* form_page_;
    QPushButton *new_npc_, *script_, *duplicate_, *add_component_, *delete_;
};

} // namespace resource_manager
