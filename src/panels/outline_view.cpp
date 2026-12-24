#include "outline_view.h"

#include <QPainter>
#include <QRegularExpression>
#include <cmath>

namespace resource_manager {

Outline read_outline(const QString& path) {
    Outline out;
    static const QRegularExpression space("\\s+");
    std::vector<double> numbers;
    for (const QString& word : path.split(space, Qt::SkipEmptyParts)) {
        bool ok = false;
        const double n = word.toDouble(&ok);
        if (!ok || !std::isfinite(n)) {
            out.whole = false;
            continue;
        }
        numbers.push_back(n);
    }
    out.whole = out.whole && numbers.size() % 3 == 0;
    for (size_t i = 0; i + 2 < numbers.size(); i += 3) {
        out.corners << QPointF(numbers[i], numbers[i + 2]);
        out.heights.push_back(numbers[i + 1]);
    }
    return out;
}

double Outline::area() const {
    double twice = 0;
    for (qsizetype i = 0; i < corners.size(); ++i) {
        const QPointF a = corners[i], b = corners[(i + 1) % corners.size()];
        twice += a.x() * b.y() - b.x() * a.y();
    }
    return std::abs(twice) / 2;
}

OutlineView::OutlineView(QWidget* parent) : QWidget(parent) { setFixedHeight(230); }

void OutlineView::show_path(const QString& path) {
    outline_ = read_outline(path);
    update();
}

void OutlineView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    const QColor ink = palette().color(QPalette::Text);
    p.setPen(ink);
    if (outline_.corners.size() < 3) {
        p.drawText(rect(), Qt::AlignCenter, "No outline");
        return;
    }
    const QRectF box = outline_.corners.boundingRect();
    const QRectF room = QRectF(rect()).adjusted(16, 16, -16, -30);
    const double scale = std::min(room.width() / std::max(box.width(), 1.0), room.height() / std::max(box.height(), 1.0));
    // As on a map of the zone: x to the right, z down
    QTransform at;
    at.translate(room.center().x(), room.center().y());
    at.scale(scale, scale);
    at.translate(-box.center().x(), -box.center().y());
    QColor fill = palette().color(QPalette::Highlight);
    p.setPen(QPen(fill, 2));
    fill.setAlpha(60);
    p.setBrush(fill);
    const QPolygonF shown = at.map(outline_.corners);
    p.drawPolygon(shown);
    p.setBrush(palette().color(QPalette::Highlight));
    p.setPen(Qt::NoPen);
    if (shown.size() <= 60) for (const QPointF& c : shown) p.drawEllipse(c, 3, 3);
    p.setPen(ink);
    p.drawText(QRectF(rect()).adjusted(8, 0, -8, -6), Qt::AlignBottom | Qt::AlignHCenter,
               QString("%1 x %2, %3 corners").arg(qRound(box.width())).arg(qRound(box.height())).arg(outline_.corners.size()));
}

} // namespace resource_manager
