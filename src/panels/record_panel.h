#pragma once
// record_panel.h — one thing at a time (an object, a mission, a zone …) with its rows from
// every table that describes it, all editable.

#include "core/editor.h"
#include "core/relations.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

namespace cdclient_manager {

class RecordPanel : public QWidget {
    Q_OBJECT
public:
    RecordPanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    void reload();
    // kind: the table of the thing, e.g. "Objects".
    void show_record(const std::string& kind_table, qlonglong key);
    qlonglong current() const { return key_; }

    // A copy of the open one under a new number, with the rows that belong to it alone.
    // Components are shared with the original unless own_components. Returns whether it worked.
    bool duplicate(qlonglong new_key, bool own_components);
    // A component with a new row of its own where the type has a table.
    bool add_component(int type);
    // Give this object its own copy of a component that others use too.
    bool separate_component(int64_t registry_rowid);
    // The lowest number above all used ones.
    qlonglong free_key() const;

signals:
    void status_message(const QString& msg);
    void go_to_row(const std::string& table, int64_t rowid);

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
    void add_section(const QString& title, const std::string& table, const std::string& where,
                     const RowValues& new_row, int64_t registry_rowid = -1);
    void item_edited(QTreeWidgetItem* item, int column);
    void context_menu(const QPoint& pos);
    void ask_duplicate();
    void ask_component();
    void remove_record();
    int component_users(int type, qlonglong component_id) const;

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    qlonglong key_ = -1;
    bool filling_ = false;

    QComboBox* kind_box_;
    QLineEdit* search_;
    QListWidget* list_;
    QLabel* title_;
    QTreeWidget* tree_;
    QPushButton *duplicate_, *add_component_, *delete_;
};

} // namespace cdclient_manager
