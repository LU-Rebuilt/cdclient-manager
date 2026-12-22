#pragma once
// schema_diagram_panel.h — Visual ER diagram panel showing CDClient FK relationships.
//
// Decoded from the sysdiagrams OLE2 blob at DB load time.  Displays:
//   - Table boxes (name header + column list) laid out using the SSMS X/Y positions
//   - FK relationship lines connecting parent → child tables
//   - Tables that exist in the DB but have no FK connections highlighted separately
//   - Color coding: tables with FKs (blue header), isolated tables (grey header)
//
// Interaction:
//   - Click a table box to highlight it and its FK edges
//   - Double-click to open that table in the Browse & Edit tab
//   - Mouse-wheel zoom, middle-drag pan (via ZoomableView from tool-common)
//   - Filter bar to search/highlight tables by name

#include "core/db_manager.h"
#include "core/sysdiagrams_decoder.h"

#include <QWidget>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGraphicsItem>
#include <QLineEdit>
#include <QLabel>
#include <QWheelEvent>

namespace cdclient_manager {

// ---- Graphics items --------------------------------------------------------

class TableBoxItem : public QGraphicsItem {
public:
    TableBoxItem(const std::string& name,
                 const std::vector<std::string>& columns,
                 bool has_fk,
                 QGraphicsItem* parent = nullptr);

    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override;

    const std::string& table_name() const { return name_; }
    void set_highlighted(bool h) { highlighted_ = h; update(); }

    // Center-left / center-right anchor points for FK lines
    QPointF left_anchor()  const;
    QPointF right_anchor() const;

    static constexpr int kHeaderH  = 24;
    static constexpr int kRowH     = 16;
    static constexpr int kWidth    = 200;
    static constexpr int kMaxRows  = 12;  // cap visible rows; show "…N more" below

private:
    std::string name_;
    std::vector<std::string> columns_;
    bool has_fk_;
    bool highlighted_ = false;
};

class FkLineItem : public QGraphicsItem {
public:
    FkLineItem(TableBoxItem* parent_box, TableBoxItem* child_box,
               const std::string& column, QGraphicsItem* parent = nullptr);

    QRectF boundingRect() const override;
    void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override;

    void set_highlighted(bool h) { highlighted_ = h; update(); }
    void update_endpoints();

private:
    TableBoxItem* parent_box_;
    TableBoxItem* child_box_;
    std::string   column_;
    bool highlighted_ = false;
};

// ---- Panel -----------------------------------------------------------------

class SchemaDiagramPanel : public QWidget {
    Q_OBJECT
public:
    explicit SchemaDiagramPanel(DbManager& db, QWidget* parent = nullptr);

    // Re-decode sysdiagrams and rebuild the scene.
    void reload();

    // Called by MainWindow to switch Browse tab to this table.
    // Connected to signal below.

    // Fit the whole diagram into the viewport (e.g. after tab switch).
    void fit_view();

signals:
    void table_activated(const QString& table_name);
    void status_message(const QString& msg);

private slots:
    void on_filter_changed(const QString& text);

private:
    void build_scene(const DiagramData& data);
    void clear_scene();
    void highlight_table(const std::string& name);

    DbManager& db_;
    QGraphicsScene* scene_;
    QGraphicsView*  view_;       // actual runtime type is DiagramView (defined in .cpp)
    QLineEdit*      filter_edit_;
    QLabel*         stats_label_;

    std::unordered_map<std::string, TableBoxItem*> table_items_;
    std::vector<FkLineItem*>                        fk_lines_;
};

} // namespace cdclient_manager
