#pragma once
// simulator_panel.h — "Try it": open a package or smash an enemy thousands of times.

#include "core/loot_run.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QTreeWidget>
#include <QWidget>

namespace cdclient_manager {

class SimulatorPanel : public QWidget {
    Q_OBJECT
public:
    SimulatorPanel(DbManager& db, Names& names, QWidget* parent = nullptr);
    void reload();
    // An object that drops something, or else a loot matrix alone. False: it drops nothing.
    bool set_object(qlonglong object);
    void set_matrix(int matrix);
    void run();
    const LootRun& result() const { return result_; }

signals:
    void open_record(const std::string& table, qlonglong key);

private:
    DbManager& db_;
    Names& names_;
    int level_ = 1;
    uint32_t seed_ = 1;
    LootRun result_;

    QLabel *what_, *summary_;
    QSpinBox *matrix_, *coins_, *runs_;
    QLineEdit* filter_;
    QTreeWidget* tree_;
};

} // namespace cdclient_manager
