#pragma once
// bulk_dialog.h — "Change many": one column of many rows, with what it would do shown first.

#include "core/bulk.h"

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>

namespace cdclient_manager {

class BulkDialog : public QDialog {
    Q_OBJECT
public:
    // One choice of a column. Lists have columns of several tables, each with rows of its own.
    struct Column {
        QString title;
        std::string name;
        std::vector<BulkRow> rows;
        QString note = {};  // e.g. what else the change would reach
    };
    BulkDialog(Editor& editor, std::vector<Column> columns, const QString& what, QWidget* parent = nullptr);

    void choose(int column, const BulkOperation& operation);
    const BulkPlan& plan() const { return plan_; }
    bool apply();

private:
    BulkOperation operation() const;
    void look();

    Editor& editor_;
    std::vector<Column> columns_;
    BulkPlan plan_;

    QComboBox *column_, *kind_;
    QLineEdit *value_, *with_, *least_, *most_;
    QWidget *with_row_, *limits_;
    QLabel* summary_;
    QTreeWidget* tree_;
    QPushButton* apply_;
};

} // namespace cdclient_manager
