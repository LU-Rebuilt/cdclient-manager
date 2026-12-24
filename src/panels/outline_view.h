#pragma once
// outline_view.h — a property's building area from above. PropertyTemplate.path is a row of
// numbers: "x y z x y z ...", its corners in the zone.

#include <QPolygonF>
#include <QString>
#include <QWidget>
#include <vector>

namespace resource_manager {

struct Outline {
    QPolygonF corners;            // x and z
    std::vector<double> heights;  // the y of each
    bool whole = true;            // every number could be read, and each corner has its three
    double area() const;          // in square units
};
Outline read_outline(const QString& path);

class OutlineView : public QWidget {
    Q_OBJECT
public:
    explicit OutlineView(QWidget* parent = nullptr);
    void show_path(const QString& path);
    const Outline& outline() const { return outline_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Outline outline_;
};

} // namespace resource_manager
