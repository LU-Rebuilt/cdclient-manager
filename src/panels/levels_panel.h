#pragma once
// levels_panel.h — "Levels": the U-Score every level needs, as a chart and a table to edit, and
// what players get on the way up.

#include "core/editor.h"
#include "core/relations.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSpinBox>
#include <QTableWidget>
#include <QTreeWidget>
#include <QWidget>

namespace resource_manager {

struct Level {
    int64_t rowid = 0;
    int number = 0;
    qlonglong score = 0;  // in all
    qlonglong step = 0;   // from the level before
};
std::vector<Level> read_levels(DbManager& db);  // by number
// Make every step to a level from `from` on longer or shorter. The levels before keep theirs.
void scale_steps(Batch& batch, const std::vector<Level>& levels, int from, double factor);
// "25 more places in the backpack"
QString reward_text(DbManager& db, Names& names, int type, qlonglong value, int count);

// One bar for each level
class LevelChart : public QWidget {
    Q_OBJECT
public:
    explicit LevelChart(QWidget* parent = nullptr);
    void show_levels(std::vector<Level> levels, std::map<int, QString> rewards);
    void set_total(bool on) { total_ = on; update(); }  // the whole score instead of the step
    void set_selected(int number) { selected_ = number; update(); }
    int level_at(QPointF at) const;  // 0: none

signals:
    void clicked(int number);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QRectF plot() const;
    std::vector<Level> levels_;
    std::map<int, QString> rewards_;
    bool total_ = false;
    int selected_ = 0, hover_ = 0;
};

class LevelsPanel : public QWidget {
    Q_OBJECT
public:
    LevelsPanel(Editor& editor, Names& names, QWidget* parent = nullptr);
    void reload();
    bool scale(int from, double factor);
    bool add_level();
    LevelChart* chart() const { return chart_; }
    QTableWidget* table() const { return table_; }

signals:
    void status_message(const QString& msg);
    void open_record(const std::string& table, qlonglong key);

private:
    void cell_edited(int row, int column);

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    std::vector<Level> levels_;
    bool filling_ = false;

    LevelChart* chart_;
    QTableWidget* table_;
    QTreeWidget* rewards_;
    QSpinBox* from_;
    QDoubleSpinBox* factor_;
    QLabel* cap_;
};

} // namespace resource_manager
