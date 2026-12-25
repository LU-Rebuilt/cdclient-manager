#pragma once
// zone_view.h — "What is there": the objects of a zone by kind, and where they stand.

#include "core/editor.h"
#include "core/zone_edit.h"
#include "core/zone_files.h"

#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>

namespace resource_manager {

// The zone from above: a dot for every object, the chosen ones on top. The wheel makes it larger,
// and dragging moves it.
// Drawn as the game's own map: x grows to the left and z upward.
class ZoneMap : public QWidget {
    Q_OBJECT
public:
    explicit ZoneMap(QWidget* parent = nullptr);
    void show_places(std::vector<QPointF> all);
    void choose(std::vector<QPointF> chosen);
    void show_ground(const QImage& picture, const QRectF& area);
    // A place that is being chosen, and where it looks (degrees; 0 is up, 90 to the left). Clicking asks for another.
    void mark(std::optional<QPointF> spot, double turn = 0);
    // What the map covers: without the few objects that are far from all others.
    static QRectF frame(const std::vector<QPointF>& places);

signals:
    void clicked(QPointF spot);

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    double scale() const;  // pixels for one step in the zone
    QPointF place(const QPointF& pixel) const;

    std::vector<QPointF> all_, chosen_;
    QRectF frame_;
    QImage ground_;
    QRectF ground_area_;
    std::optional<QPointF> mark_;
    double turn_ = 0, zoom_ = 1;
    QPointF middle_;  // what is in the middle of the widget
    QPointF pressed_, last_;
    bool dragged_ = false;
};

class ZoneView : public QWidget {
    Q_OBJECT
public:
    ZoneView(Editor& editor, Names& names, QWidget* parent = nullptr);
    void show_zone(qlonglong zone);
    QTreeWidget* tree() const { return tree_; }

signals:
    void open_record(const std::string& table, qlonglong key);
    void status_message(const QString& message);

private:
    void filter();
    void choose();
    void ask_own();

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    qlonglong number_ = -1;
    std::optional<ZoneFile> zone_;
    QString read_;  // which file, so it is read once
    QPushButton *put_, *own_;
    QLabel* about_;
    QLineEdit* search_;
    QTreeWidget* tree_;
    ZoneMap* map_;
};

// "Where it stands": the zones an object is in, and where in the chosen one. Puts it into others.
class ObjectZonesView : public QWidget {
    Q_OBJECT
public:
    ObjectZonesView(Editor& editor, Names& names, QWidget* parent = nullptr);
    void show_object(qlonglong object);
    // Takes the chosen place out of its zone.
    bool take_out(bool ask = true);
    QTreeWidget* tree() const { return tree_; }

signals:
    void open_record(const std::string& table, qlonglong key);
    void status_message(const QString& message);

private:
    void choose();
    const Placement* chosen() const;  // the place itself, not only its zone
    void put(bool move);

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    QPushButton *put_, *move_, *out_;
    ZoneAtlas atlas_;
    std::vector<ZoneAtlas::Place> places_;
    qlonglong object_ = -1;
    QLabel* about_;
    QTreeWidget* tree_;
    ZoneMap* map_;
};

} // namespace resource_manager
