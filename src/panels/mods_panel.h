#pragma once
// mods_panel.h — "Mods": the mods in the database and in the client's files, and taking one out.

#include "core/client_mods.h"
#include "core/db_mods.h"
#include "core/db_manager.h"

#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QWidget>
#include <optional>

namespace resource_manager {

class ModsPanel : public QWidget {
    Q_OBJECT
public:
    explicit ModsPanel(Editor& editor, QWidget* parent = nullptr);

    void reload();
    // The files of a package, after a question that says what they do. ask: false in tests.
    bool install(const QString& package, bool ask = true);
    // By name: its files, and its rows and texts in the database.
    bool remove(const QString& name, bool ask = true);
    QTreeWidget* tree() const { return tree_; }
    QString client() const { return mods_ ? mods_->client() : QString(); }

signals:
    void status_message(const QString& msg);
    void failed(const QString& msg);

protected:
    void showEvent(QShowEvent* event) override;

private:
    Editor& editor_;
    DbManager& db_;
    std::optional<ClientMods> mods_;
    QLabel* about_;
    QTreeWidget* tree_;
    QPushButton *install_, *remove_;
};

} // namespace resource_manager
