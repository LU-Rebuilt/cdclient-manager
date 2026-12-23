#pragma once
// npc_dialog.h — "New NPC": fills in an NpcPlan.

#include "core/npc.h"
#include "preview_view.h"
#include "core/relations.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QSpinBox>
#include <QTreeWidget>

namespace cdclient_manager {

class NpcDialog : public QDialog {
    Q_OBJECT
public:
    NpcDialog(DbManager& db, Names& names, QWidget* parent = nullptr);
    NpcPlan plan() const;
    // Take over looks and clothes of this object.
    void look_like(qlonglong object);

private:
    QWidget* looks_page();
    QWidget* role_page();
    QWidget* fight_page();
    void add_item(QListWidget* list, const std::string& table, qlonglong key);
    QWidget* list_of(QListWidget*& list, const std::string& table, const std::string& key, const QString& what);
    QComboBox* colors() const;

    DbManager& db_;
    Names& names_;
    QLineEdit *name_, *internal_, *description_, *server_script_, *client_script_;
    QCheckBox *name_tag_, *smashable_, *shop_;
    QComboBox *chest_, *legs_, *haircolor_;
    QSpinBox *hairstyle_, *chestdecal_, *eyebrows_, *eyes_, *mouth_, *health_, *faction_, *refresh_, *matrix_;
    QDoubleSpinBox *armor_, *buy_, *sell_;
    QListWidget *wears_, *skills_;
    QTreeWidget* missions_;
    PreviewView* preview_;
};

} // namespace cdclient_manager
