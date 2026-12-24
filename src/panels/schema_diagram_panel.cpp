#include "schema_diagram_panel.h"

#include <QPainter>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGraphicsSceneMouseEvent>
#include <QStyleOptionGraphicsItem>
#include <QFont>
#include <QFontMetrics>
#include <QApplication>
#include <QPen>
#include <QBrush>
#include <QWheelEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

// QGraphicsView with wheel zoom and auto-fit on first show/resize.
class DiagramView : public QGraphicsView {
public:
    explicit DiagramView(QGraphicsScene* scene, QWidget* parent = nullptr)
        : QGraphicsView(scene, parent) {}

    void do_fit() {
        if (scene()->items().isEmpty()) return;
        fitInView(scene()->itemsBoundingRect(), Qt::KeepAspectRatio);
        // Zoom out 10% so items aren't touching the edges.
        QTransform t = transform();
        setTransform(t * QTransform::fromScale(0.9, 0.9));
        fitted_ = true;
    }

protected:
    void wheelEvent(QWheelEvent* e) override {
        double factor = e->angleDelta().y() > 0 ? 1.15 : 1.0/1.15;
        scale(factor, factor);
    }
    void resizeEvent(QResizeEvent* e) override {
        QGraphicsView::resizeEvent(e);
        if (!fitted_) do_fit();
    }
    void showEvent(QShowEvent* e) override {
        QGraphicsView::showEvent(e);
        // Re-fit whenever the view becomes visible (e.g. tab switch).
        do_fit();
    }

public:
    bool fitted_ = false;
};

namespace cdclient_manager {

// ---------------------------------------------------------------------------
// TableBoxItem
// ---------------------------------------------------------------------------

TableBoxItem::TableBoxItem(const std::string& name,
                           const std::vector<std::string>& columns,
                           bool has_fk,
                           QGraphicsItem* parent)
    : QGraphicsItem(parent), name_(name), columns_(columns), has_fk_(has_fk) {
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setAcceptHoverEvents(true);
}

QRectF TableBoxItem::boundingRect() const {
    int visible = std::min(int(columns_.size()), kMaxRows);
    bool overflow = int(columns_.size()) > kMaxRows;
    int h = kHeaderH + visible * kRowH + (overflow ? kRowH : 0) + 4;
    return QRectF(0, 0, kWidth, h);
}

void TableBoxItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) {
    QRectF r = boundingRect();
    const bool dark = QApplication::palette().color(QPalette::Base).lightness() < 128;
    auto shade = [dark](int light, int in_dark) { const int v = dark ? in_dark : light; return QColor(v, v, v); };

    // Shadow
    p->setPen(Qt::NoPen);
    p->setBrush(QColor(0,0,0,40));
    p->drawRoundedRect(r.adjusted(3,3,3,3), 4, 4);

    // Body
    p->setBrush(highlighted_ ? (dark ? QColor(80,70,30) : QColor(255,255,220)) : shade(248, 52));
    p->setPen(QPen(highlighted_ ? QColor(200,150,0) : shade(160, 95), highlighted_ ? 2 : 1));
    p->drawRoundedRect(r, 4, 4);

    // Header bar
    QColor hdr_color = has_fk_ ? QColor(70, 130, 180) : QColor(130, 130, 130);
    p->setBrush(hdr_color);
    p->setPen(Qt::NoPen);
    p->drawRoundedRect(QRectF(0, 0, kWidth, kHeaderH), 4, 4);
    p->drawRect(QRectF(0, kHeaderH/2, kWidth, kHeaderH/2)); // square off bottom of header

    // Table name
    p->setPen(Qt::white);
    QFont f = p->font();
    f.setBold(true);
    f.setPointSize(9);
    p->setFont(f);
    p->drawText(QRectF(6, 0, kWidth-12, kHeaderH),
                Qt::AlignVCenter | Qt::AlignLeft,
                QString::fromStdString(name_));

    // Column rows (capped at kMaxRows)
    f.setBold(false);
    f.setPointSize(8);
    p->setFont(f);
    int visible = std::min(int(columns_.size()), kMaxRows);
    for (int i = 0; i < visible; ++i) {
        int y = kHeaderH + i * kRowH;
        if (i % 2 == 0) {
            p->setPen(Qt::NoPen);
            p->setBrush(highlighted_ && dark ? QColor(92,81,38) : shade(240, 60));
            p->drawRect(1, y, kWidth-2, kRowH);
        }
        p->setPen(shade(60, 225));
        p->drawText(QRectF(8, y, kWidth-16, kRowH),
                    Qt::AlignVCenter | Qt::AlignLeft,
                    QString::fromStdString(columns_[i]));
    }
    // Overflow indicator
    if (int(columns_.size()) > kMaxRows) {
        int y = kHeaderH + visible * kRowH;
        p->setPen(Qt::NoPen);
        p->setBrush(shade(230, 68));
        p->drawRect(1, y, kWidth-2, kRowH);
        p->setPen(shade(120, 160));
        f.setItalic(true);
        p->setFont(f);
        p->drawText(QRectF(8, y, kWidth-16, kRowH),
                    Qt::AlignVCenter | Qt::AlignLeft,
                    QString("…and %1 more").arg(int(columns_.size()) - kMaxRows));
        f.setItalic(false);
        p->setFont(f);
    }
    // Bottom border
    p->setPen(QPen(shade(160, 95), 1));
    p->setBrush(Qt::NoBrush);
    p->drawRoundedRect(r, 4, 4);
}

QPointF TableBoxItem::left_anchor() const {
    return pos() + QPointF(0, kHeaderH/2.0);
}
QPointF TableBoxItem::right_anchor() const {
    return pos() + QPointF(kWidth, kHeaderH/2.0);
}

// ---------------------------------------------------------------------------
// FkLineItem
// ---------------------------------------------------------------------------

FkLineItem::FkLineItem(TableBoxItem* parent_box, TableBoxItem* child_box,
                       const std::string& column, QGraphicsItem* parent)
    : QGraphicsItem(parent), parent_box_(parent_box),
      child_box_(child_box), column_(column) {
    setZValue(-1);
}

void FkLineItem::update_endpoints() { prepareGeometryChange(); }

QRectF FkLineItem::boundingRect() const {
    QPointF p1 = parent_box_->right_anchor();
    QPointF p2 = child_box_->left_anchor();
    // Use right→left or left→right depending on relative position
    if (child_box_->pos().x() < parent_box_->pos().x()) {
        p1 = parent_box_->left_anchor();
        p2 = child_box_->right_anchor();
    }
    return QRectF(p1, p2).normalized().adjusted(-20,-10,20,10);
}

void FkLineItem::paint(QPainter* p, const QStyleOptionGraphicsItem*, QWidget*) {
    QPointF src = parent_box_->right_anchor();
    QPointF dst = child_box_->left_anchor();
    if (child_box_->pos().x() < parent_box_->pos().x()) {
        src = parent_box_->left_anchor();
        dst = child_box_->right_anchor();
    }

    QColor line_color = highlighted_ ? QColor(220,80,0) : QColor(100,160,220);
    QPen pen(line_color, highlighted_ ? 2.5 : 1.5);
    pen.setStyle(Qt::SolidLine);
    p->setPen(pen);

    // Bezier curve
    double dx = (dst.x() - src.x()) * 0.5;
    QPainterPath path;
    path.moveTo(src);
    path.cubicTo(src + QPointF(std::abs(dx), 0),
                 dst - QPointF(std::abs(dx), 0),
                 dst);
    p->drawPath(path);

    // Arrowhead at dst
    QPointF dir = dst - (dst - QPointF(std::abs(dx)*0.1, 0));
    double ang = std::atan2(dir.y(), dir.x());
    // Approximate: just draw a small filled triangle
    QPolygonF arrow;
    double alen = 8, awidth = 4;
    QPointF tip = dst;
    QPointF base_mid = tip - QPointF(std::cos(ang)*alen, std::sin(ang)*alen);
    QPointF left  = base_mid + QPointF(-std::sin(ang)*awidth,  std::cos(ang)*awidth);
    QPointF right = base_mid + QPointF( std::sin(ang)*awidth, -std::cos(ang)*awidth);
    arrow << tip << left << right;
    p->setBrush(line_color);
    p->setPen(Qt::NoPen);
    p->drawPolygon(arrow);

    // Column label at midpoint
    if (highlighted_ && !column_.empty()) {
        QPointF mid = path.pointAtPercent(0.5);
        p->setPen(QApplication::palette().color(QPalette::Base).lightness() < 128 ? QColor(255,190,130) : QColor(80,40,0));
        QFont f = p->font();
        f.setPointSize(7);
        p->setFont(f);
        p->drawText(mid + QPointF(2,-4), QString::fromStdString(column_));
    }
}

// ---------------------------------------------------------------------------
// SchemaDiagramPanel
// ---------------------------------------------------------------------------

SchemaDiagramPanel::SchemaDiagramPanel(DbManager& db, QWidget* parent)
    : QWidget(parent), db_(db) {

    scene_ = new QGraphicsScene(this);
    view_  = new DiagramView(scene_, this);
    view_->setRenderHint(QPainter::Antialiasing);
    view_->setDragMode(QGraphicsView::ScrollHandDrag);

    filter_edit_ = new QLineEdit;
    filter_edit_->setPlaceholderText("Filter tables…");
    connect(filter_edit_, &QLineEdit::textChanged,
            this, &SchemaDiagramPanel::on_filter_changed);

    stats_label_ = new QLabel("No diagram loaded");

    auto* top_bar = new QHBoxLayout;
    top_bar->addWidget(filter_edit_);
    top_bar->addWidget(stats_label_);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    layout->addLayout(top_bar);
    layout->addWidget(view_);
}

void SchemaDiagramPanel::reload() {
    clear_scene();
    if (!db_.is_open()) return;

    emit status_message("Decoding sysdiagrams…");
    DiagramData data = decode_sysdiagrams(db_);

    if (!data.error.empty()) {
        stats_label_->setText(QString("sysdiagrams: %1").arg(
            QString::fromStdString(data.error)));
        emit status_message(QString::fromStdString(data.error));
        return;
    }

    build_scene(data);
}

void SchemaDiagramPanel::fit_view() {
    static_cast<DiagramView*>(view_)->do_fit();
}

void SchemaDiagramPanel::clear_scene() {
    scene_->clear();
    table_items_.clear();
    fk_lines_.clear();
}

// ---------------------------------------------------------------------------
// Hierarchical (Sugiyama-style) layout
//
// 1. Assign ranks: roots (no incoming FK edges) get rank 0; every other node
//    gets max(parent_rank)+1.  Nodes absent from the live DB are skipped.
// 2. Order nodes within each rank using two-pass barycenter heuristic to
//    reduce edge crossings.
// 3. Place: X = rank * (kBoxW + kHGap), Y = position_in_rank * (tallest_box + kVGap).
// 4. Tables with no FK connections at all are placed in a grid below the graph.
// ---------------------------------------------------------------------------

static constexpr double kBoxW  = 210;
static constexpr double kHGap  = 50;   // horizontal gap between ranks
static constexpr double kVGap  = 12;   // vertical gap between nodes in a rank

void SchemaDiagramPanel::build_scene(const DiagramData& data) {
    auto db_tables = db_.table_names();
    std::unordered_set<std::string> db_set(db_tables.begin(), db_tables.end());

    // Filter FKs to only those whose both tables exist in the DB.
    std::vector<FkRelationship> live_fks;
    for (const auto& fk : data.fks)
        if (db_set.count(fk.parent) && db_set.count(fk.child))
            live_fks.push_back(fk);

    // Build adjacency: parent → children, child → parents (for rank assignment).
    std::unordered_map<std::string, std::vector<std::string>> children, parents;
    for (const auto& fk : live_fks) {
        children[fk.parent].push_back(fk.child);
        parents[fk.child].push_back(fk.parent);
    }

    std::unordered_set<std::string> fk_nodes;
    for (const auto& fk : live_fks) { fk_nodes.insert(fk.parent); fk_nodes.insert(fk.child); }

    // ---- Rank assignment (longest path from roots) -------------------------
    std::unordered_map<std::string, int> rank;
    // Roots: in fk_nodes but with no parents.
    std::vector<std::string> roots;
    for (const auto& n : fk_nodes)
        if (!parents.count(n)) roots.push_back(n);

    // BFS / iterative longest-path.
    for (const auto& n : fk_nodes) rank[n] = 0;
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto& fk : live_fks) {
            int want = rank[fk.parent] + 1;
            if (want > rank[fk.child]) { rank[fk.child] = want; changed = true; }
        }
    }

    // Group nodes by rank.
    int max_rank = 0;
    for (const auto& [n, r] : rank) max_rank = std::max(max_rank, r);
    std::vector<std::vector<std::string>> layers(max_rank + 1);
    for (const auto& [n, r] : rank) layers[r].push_back(n);

    // ---- Barycenter ordering (two sweeps) ----------------------------------
    // Sort each layer initially alphabetically for a deterministic baseline.
    for (auto& layer : layers) std::sort(layer.begin(), layer.end());

    auto node_pos_in_layer = [&](const std::string& n) -> double {
        int r = rank.count(n) ? rank[n] : -1;
        if (r < 0) return 0;
        auto& lay = layers[r];
        for (size_t i = 0; i < lay.size(); ++i)
            if (lay[i] == n) return double(i);
        return 0;
    };

    for (int sweep = 0; sweep < 4; ++sweep) {
        // Forward sweep: sort by average parent position.
        for (int r = 1; r <= max_rank; ++r) {
            auto& layer = layers[r];
            std::sort(layer.begin(), layer.end(), [&](const std::string& a, const std::string& b) {
                auto avg = [&](const std::string& n) {
                    auto it = parents.find(n);
                    if (it == parents.end() || it->second.empty()) return 0.0;
                    double sum = 0;
                    for (const auto& p : it->second) sum += node_pos_in_layer(p);
                    return sum / it->second.size();
                };
                return avg(a) < avg(b);
            });
        }
        // Backward sweep: sort by average child position.
        for (int r = max_rank - 1; r >= 0; --r) {
            auto& layer = layers[r];
            std::sort(layer.begin(), layer.end(), [&](const std::string& a, const std::string& b) {
                auto avg = [&](const std::string& n) {
                    auto it = children.find(n);
                    if (it == children.end() || it->second.empty()) return 0.0;
                    double sum = 0;
                    for (const auto& c : it->second) sum += node_pos_in_layer(c);
                    return sum / it->second.size();
                };
                return avg(a) < avg(b);
            });
        }
    }

    // ---- Compute box heights per node (capped at kMaxRows) -----------------
    std::unordered_map<std::string, double> box_height;
    for (const auto& tbl : db_tables) {
        if (tbl.starts_with("_")) continue;
        int ncols    = int(db_.column_names(tbl).size());
        int visible  = std::min(ncols, TableBoxItem::kMaxRows);
        bool overflow = ncols > TableBoxItem::kMaxRows;
        box_height[tbl] = TableBoxItem::kHeaderH
                        + visible * TableBoxItem::kRowH
                        + (overflow ? TableBoxItem::kRowH : 0) + 4.0;
    }

    // Per-rank cumulative Y positions.
    std::vector<std::vector<double>> rank_y(max_rank + 1);
    for (int r = 0; r <= max_rank; ++r) {
        double y = 0;
        for (const auto& n : layers[r]) {
            rank_y[r].push_back(y);
            y += box_height.count(n) ? box_height[n] + kVGap : 200 + kVGap;
        }
    }

    // ---- Place FK-connected nodes ------------------------------------------
    double x_base = 0;
    for (int r = 0; r <= max_rank; ++r) {
        for (size_t i = 0; i < layers[r].size(); ++i) {
            const auto& n = layers[r][i];
            if (!db_set.count(n)) continue;
            auto cols = db_.column_names(n);
            auto* box = new TableBoxItem(n, cols, true);
            box->setPos(x_base, rank_y[r][i]);
            scene_->addItem(box);
            table_items_[n] = box;
        }
        x_base += kBoxW + kHGap;
    }

    // ---- Isolated tables (no FK connections) in a grid below ---------------
    std::vector<std::string> isolated;
    for (const auto& tbl : db_tables) {
        if (tbl.starts_with("_")) continue;
        if (!fk_nodes.count(tbl)) isolated.push_back(tbl);
    }
    std::sort(isolated.begin(), isolated.end());

    // Find bottom of the FK graph.
    double grid_y_start = 0;
    for (const auto& [n, box] : table_items_) {
        double bot = box->pos().y() + box->boundingRect().height();
        grid_y_start = std::max(grid_y_start, bot);
    }
    grid_y_start += 80;

    // Use uniform row height for the isolated grid (max capped height).
    constexpr int kGridCols = 6;
    constexpr double kGridColW  = kBoxW + 20;
    constexpr double kGridRowH  = TableBoxItem::kHeaderH
                                + TableBoxItem::kMaxRows * TableBoxItem::kRowH
                                + TableBoxItem::kRowH + 4 + kVGap;  // max box height
    for (size_t i = 0; i < isolated.size(); ++i) {
        const auto& tbl = isolated[i];
        auto cols = db_.column_names(tbl);
        auto* box = new TableBoxItem(tbl, cols, false);
        double gx = double(i % kGridCols) * kGridColW;
        double gy = grid_y_start + double(i / kGridCols) * kGridRowH;
        box->setPos(gx, gy);
        scene_->addItem(box);
        table_items_[tbl] = box;
    }

    // ---- FK lines ----------------------------------------------------------
    for (const auto& fk : live_fks) {
        auto pit = table_items_.find(fk.parent);
        auto cit = table_items_.find(fk.child);
        if (pit == table_items_.end() || cit == table_items_.end()) continue;
        auto* line = new FkLineItem(pit->second, cit->second, fk.column);
        scene_->addItem(line);
        fk_lines_.push_back(line);
    }

    stats_label_->setText(
        QString("%1 tables  |  %2 FK edges  |  %3 isolated  |  %4 ranks")
            .arg(table_items_.size())
            .arg(live_fks.size())
            .arg(isolated.size())
            .arg(max_rank + 1));

    emit status_message(
        QString("ER diagram: %1 FKs, %2 ranks").arg(live_fks.size()).arg(max_rank + 1));

    // DiagramView::showEvent/resizeEvent will call do_fit() once the widget
    // has a real size; reset its flag so it re-fits on the next show.
    static_cast<DiagramView*>(view_)->fitted_ = false;
}

void SchemaDiagramPanel::highlight_table(const std::string& name) {
    // Clear all highlights
    for (auto& [n, box] : table_items_) box->set_highlighted(false);
    for (auto* line : fk_lines_)        line->set_highlighted(false);

    auto it = table_items_.find(name);
    if (it == table_items_.end()) return;

    it->second->set_highlighted(true);
    // Highlight connected FK lines
    for (auto* line : fk_lines_) {
        // FkLineItem doesn't expose parent/child names — check via cast trick:
        // Rebuild highlight by scene selection instead.
    }
    view_->centerOn(it->second);
}

void SchemaDiagramPanel::on_filter_changed(const QString& text) {
    std::string filter = text.toLower().toStdString();
    for (auto& [name, box] : table_items_) {
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
        bool match = filter.empty() || lower.find(filter) != std::string::npos;
        box->set_highlighted(match && !filter.empty());
        box->setOpacity(filter.empty() || match ? 1.0 : 0.25);
    }
}

} // namespace cdclient_manager
