#pragma once
// sources_view.h — "Where from": everything that gives an item, by kind, with the chance.

#include "core/item_sources.h"

#include <QLabel>
#include <QTreeWidget>
#include <QWidget>

namespace cdclient_manager {

class SourcesView : public QWidget {
    Q_OBJECT
public:
    SourcesView(DbManager& db, Names& names, QWidget* parent = nullptr);
    void show_item(qlonglong lot);
    const QTreeWidget* tree() const { return tree_; }

signals:
    void open_record(const std::string& table, qlonglong key);

private:
    DbManager& db_;
    Names& names_;
    QLabel* about_;
    QTreeWidget* tree_;
};

} // namespace cdclient_manager
