#pragma once
// patch_log_panel.h — Panel for managing and applying CDClient schema patches.
//
// Provides:
//   - List of all registered patches with applied status
//   - "Apply" / "Apply All" buttons
//   - FK integrity check button
//   - Patch detail viewer (SQL, description)
//   - Apply log (last 50 entries)

#include "core/db_manager.h"
#include "core/schema_patcher.h"

#include <QWidget>
#include <QListWidget>
#include <QTextEdit>
#include <QLabel>

namespace resource_manager {

class PatchLogPanel : public QWidget {
    Q_OBJECT
public:
    explicit PatchLogPanel(DbManager& db, QWidget* parent = nullptr);

    // Reload patch list from the database.
    void refresh();

signals:
    void status_message(const QString& msg);
    void patches_applied();  // emitted after any apply, so table panel can refresh

private slots:
    void on_patch_selected(QListWidgetItem* item);
    void on_apply();
    void on_apply_all();
    void on_check_integrity();

private:
    void append_log(const QString& text);

    DbManager& db_;
    SchemaPatcher patcher_;

    QListWidget* patch_list_;
    QTextEdit* sql_view_;
    QTextEdit* log_view_;
    QLabel* status_label_;
};

} // namespace resource_manager
