#pragma once
// zone_view.h — "What is there": the objects of a zone by kind, and where they stand.

#include "core/zone_files.h"

#include <QLabel>
#include <QLineEdit>
#include <QTreeWidget>
#include <QWidget>

namespace resource_manager {

// The zone from above: a dot for every object, the chosen ones on top.
class ZoneMap : public QWidget {
    Q_OBJECT
public:
    explicit ZoneMap(QWidget* parent = nullptr);
    void show_places(std::vector<QPointF> all);
    void choose(std::vector<QPointF> chosen);
    // What the map covers: without the few objects that are far from all others.
    static QRectF frame(const std::vector<QPointF>& places);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    std::vector<QPointF> all_, chosen_;
    QRectF frame_;
};

class ZoneView : public QWidget {
    Q_OBJECT
public:
    ZoneView(DbManager& db, Names& names, QWidget* parent = nullptr);
    void show_zone(qlonglong zone);
    QTreeWidget* tree() const { return tree_; }

signals:
    void open_record(const std::string& table, qlonglong key);

private:
    void filter();
    void choose();

    DbManager& db_;
    Names& names_;
    std::optional<ZoneFile> zone_;
    QString read_;  // the file and its time, so it is read once
    QLabel* about_;
    QLineEdit* search_;
    QTreeWidget* tree_;
    ZoneMap* map_;
};

// "Where it stands": the zones an object is in, and where in the chosen one.
class ObjectZonesView : public QWidget {
    Q_OBJECT
public:
    ObjectZonesView(DbManager& db, Names& names, QWidget* parent = nullptr);
    void show_object(qlonglong object);
    QTreeWidget* tree() const { return tree_; }

signals:
    void open_record(const std::string& table, qlonglong key);

private:
    void choose();

    DbManager& db_;
    Names& names_;
    ZoneAtlas atlas_;
    std::vector<ZoneAtlas::Place> places_;
    qlonglong object_ = -1;
    QLabel* about_;
    QTreeWidget* tree_;
    ZoneMap* map_;
};

} // namespace resource_manager
