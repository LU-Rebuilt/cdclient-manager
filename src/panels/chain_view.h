#pragma once
// chain_view.h — "Chain": a mission with those it needs on its left and those that need it on
// its right.

#include "core/mission_graph.h"

#include <QGraphicsView>
#include <QLabel>
#include <QSpinBox>
#include <QWidget>

namespace resource_manager {

class ChainView : public QWidget {
    Q_OBJECT
public:
    ChainView(DbManager& db, Names& names, QWidget* parent = nullptr);
    void show_mission(qlonglong mission);
    // The missions on the picture and how many steps away they are; needed ones below 0.
    const std::map<qlonglong, int>& shown() const { return shown_; }

signals:
    void open_record(const std::string& table, qlonglong key);

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    void draw();

    DbManager& db_;
    Names& names_;
    qlonglong mission_ = -1;
    MissionGraph graph_;
    std::map<qlonglong, int> shown_;

    QSpinBox* steps_;
    QLabel *about_, *problems_;
    QGraphicsScene* scene_;
    QGraphicsView* view_;
};

} // namespace resource_manager
