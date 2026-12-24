#pragma once
// place_dialog.h — "Put it into a zone": a spot on the map, a height, a direction.

#include "core/editor.h"
#include "core/relations.h"
#include "core/zone_edit.h"
#include "zone_view.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QPushButton>
#include <QTreeWidget>

namespace resource_manager {

class PlaceDialog : public QDialog {
    Q_OBJECT
public:
    PlaceDialog(Editor& editor, Names& names, qlonglong object, QWidget* parent = nullptr);
    bool choose_zone(qlonglong zone);  // false: it has no file here
    bool move(quint64 id);             // this one of the chosen zone, instead of a new one
    // Takes height and scene from there: of the ground, or of what is nearest if there is none.
    void choose_spot(QPointF spot);
    ScenePlace place() const;
    void set_place(const ScenePlace& place);
    bool save();                       // what the button does
    QString done() const { return done_; }
    ZoneMap* map() const { return map_; }

private:
    void load();
    void spot_changed();
    // Whether the game's own zones let a spawner make this kind of thing.
    bool comes_from_spawner() const;

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    qlonglong object_;
    quint64 id_ = 0;
    std::vector<std::pair<qlonglong, QString>> files_;  // of the zones
    std::vector<Scene> scenes_;
    std::shared_ptr<const Ground> ground_;
    QString done_;
    bool filling_ = false;

    QComboBox *zone_, *scene_;
    QDoubleSpinBox *x_, *y_, *z_, *turn_, *scale_, *respawn_;
    QCheckBox* spawner_;
    QPushButton *on_ground_, *save_;
    QLabel* about_;
    QTreeWidget* near_;
    ZoneMap* map_;
};

} // namespace resource_manager
