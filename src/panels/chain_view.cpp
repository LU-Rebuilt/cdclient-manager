#include "chain_view.h"

#include <QEvent>
#include <QGraphicsPathItem>
#include <QGraphicsRectItem>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace cdclient_manager {

namespace {
constexpr double kWidth = 210, kHeight = 46, kAcross = 290, kDown = 58;
constexpr size_t kMost = 300;  // missions on one picture
}

ChainView::ChainView(DbManager& db, Names& names, QWidget* parent) : QWidget(parent), db_(db), names_(names) {
    steps_ = new QSpinBox;
    steps_->setRange(1, 50);
    steps_->setValue(3);
    steps_->setToolTip("How far to follow the missions in both directions");
    connect(steps_, &QSpinBox::valueChanged, this, &ChainView::draw);
    about_ = new QLabel;
    problems_ = new QLabel;
    problems_->setWordWrap(true);
    problems_->setStyleSheet("color:#c62828; font-weight:bold;");
    scene_ = new QGraphicsScene(this);
    view_ = new QGraphicsView(scene_);
    view_->setRenderHint(QPainter::Antialiasing);
    view_->setDragMode(QGraphicsView::ScrollHandDrag);
    view_->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    view_->viewport()->installEventFilter(this);
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel("Steps:"));
    top->addWidget(steps_);
    top->addWidget(about_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(problems_);
    layout->addWidget(view_, 1);
}

void ChainView::show_mission(qlonglong mission) {
    mission_ = mission;
    try {
        graph_ = db_.is_open() ? read_missions(db_, names_) : MissionGraph();
    } catch (const DbError&) {
        graph_ = {};
    }
    draw();
}

void ChainView::draw() {
    scene_->clear();
    shown_.clear();
    QStringList problems;
    for (const MissionProblem& p : graph_.problems)
        if (p.mission == mission_) problems << p.text;
    problems_->setText(problems.join("\n"));
    problems_->setVisible(!problems.isEmpty());
    if (!graph_.missions.contains(mission_)) {
        about_->clear();
        return;
    }

    // Outwards step by step, so that a mission gets its shortest way
    shown_[mission_] = 0;
    size_t left_out = 0;
    std::map<int, std::vector<qlonglong>> columns{{0, {mission_}}};
    for (const int way : {-1, 1}) {
        std::vector<qlonglong> last{mission_};
        for (int step = 1; step <= steps_->value() && !last.empty(); ++step) {
            std::vector<qlonglong> next;
            for (qlonglong id : last) {
                const auto at = graph_.missions.find(id);
                if (at == graph_.missions.end()) continue;  // named, but not there
                std::vector<qlonglong> others = at->second.needed_by;
                if (way < 0) {
                    others.clear();
                    for (const Prerequisite& p : at->second.needs) others.push_back(p.mission);
                }
                for (qlonglong other : others) {
                    if (shown_.contains(other)) continue;
                    if (shown_.size() >= kMost) {
                        ++left_out;
                        continue;
                    }
                    shown_[other] = way * step;
                    next.push_back(other);
                }
            }
            if (!next.empty()) columns[way * step] = next;  // in the order of those they belong to
            last = next;
        }
    }

    std::map<qlonglong, QPointF> places;
    for (const auto& [column, ids] : columns)
        for (size_t i = 0; i < ids.size(); ++i)
            places[ids[i]] = {column * kAcross, (static_cast<double>(i) - (static_cast<double>(ids.size()) - 1) / 2) * kDown};

    const QColor ink = palette().color(QPalette::Text);
    for (const auto& [id, place] : places) {
        const auto at = graph_.missions.find(id);
        if (at == graph_.missions.end()) continue;
        for (const Prerequisite& p : at->second.needs) {
            const auto from = places.find(p.mission);
            if (from == places.end()) continue;
            const QPointF a = from->second + QPointF(kWidth, kHeight / 2), b = place + QPointF(0, kHeight / 2);
            const double bend = std::max(40.0, std::abs(b.x() - a.x()) / 2);
            QPainterPath path(a);
            path.cubicTo(a + QPointF(bend, 0), b - QPointF(bend, 0), b);
            auto* line = scene_->addPath(path, QPen(ink, 1.2, p.optional ? Qt::DashLine : Qt::SolidLine));
            line->setOpacity(0.55);
            line->setZValue(-1);
            const QString what = p.state == 2 ? "while doing it" : p.state != 8 ? QString("state %1").arg(p.state) : QString();
            if (!what.isEmpty()) {
                auto* text = scene_->addSimpleText(what);
                text->setBrush(ink);
                text->setScale(0.8);
                text->setPos((a + b) / 2 - QPointF(30, 16));
            }
            line->setToolTip(QString("%1 needs %2%3%4").arg(id).arg(p.mission).arg(p.optional ? " or another one" : "", what.isEmpty() ? "" : ", " + what));
        }
    }
    for (const auto& [id, place] : places) {
        const auto at = graph_.missions.find(id);
        const bool there = at != graph_.missions.end();
        QColor fill = !there || !at->second.can_start ? QColor("#ffcdd2") : at->second.is_mission ? QColor("#bbdefb") : QColor("#fff0b3");
        auto* box = scene_->addRect(0, 0, kWidth, kHeight, QPen(id == mission_ ? QColor("#0d47a1") : QColor("#607d8b"), id == mission_ ? 3 : 1), fill);
        box->setPos(place);
        box->setData(0, there ? QVariant(id) : QVariant());
        const QString name = there ? at->second.name : "not there";
        auto* text = new QGraphicsSimpleTextItem(QString::number(id) + "\n" + QFontMetrics(font()).elidedText(name, Qt::ElideRight, static_cast<int>(kWidth) - 14), box);
        text->setBrush(Qt::black);
        text->setPos(7, (kHeight - text->boundingRect().height()) / 2);
        QStringList tip{QString("%1 %2").arg(id).arg(name)};
        if (there) {
            const MissionNode& m = at->second;
            tip << (m.is_mission ? "Mission" : "Achievement");
            if (m.giver) tip << "Given by " + names_.name("Objects", m.giver);
            if (!m.expression.isEmpty()) tip << "Needs " + m.expression;
            if (!m.can_start) tip << "Can never start";
        }
        box->setToolTip(tip.join("\n"));
    }
    scene_->setSceneRect(scene_->itemsBoundingRect().adjusted(-60, -60, 60, 60));
    view_->centerOn(places[mission_] + QPointF(kWidth / 2, kHeight / 2));
    about_->setText("Left: what it needs (dashed: another one can do). Right: what needs it. Blue: missions, yellow: achievements, red: can never start. Double-click opens one." +
                    (left_out ? QString(" %1 more are not drawn.").arg(left_out) : QString()));
    about_->setWordWrap(true);
}

bool ChainView::eventFilter(QObject* object, QEvent* event) {
    if (object == view_->viewport()) {
        if (event->type() == QEvent::Wheel) {
            const double by = std::pow(1.0015, static_cast<QWheelEvent*>(event)->angleDelta().y());
            const double now = view_->transform().m11() * by;
            if (now > 0.1 && now < 4) view_->scale(by, by);
            return true;
        }
        if (event->type() == QEvent::MouseButtonDblClick) {
            for (QGraphicsItem* item : view_->items(static_cast<QMouseEvent*>(event)->pos()))
                if (item->data(0).isValid()) {
                    const qlonglong id = item->data(0).toLongLong();
                    // Later: opening it clears the scene this event is still in.
                    QMetaObject::invokeMethod(this, [this, id] { emit open_record("Missions", id); }, Qt::QueuedConnection);
                    return true;
                }
        }
    }
    return QWidget::eventFilter(object, event);
}

} // namespace cdclient_manager
