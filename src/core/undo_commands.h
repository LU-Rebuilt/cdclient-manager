#pragma once
// undo_commands.h — QUndoCommand subclasses for all editable operations.

#include "db_manager.h"
#include "table_model.h"

#include <QUndoCommand>
#include <QString>
#include <string>

namespace cdclient_manager {

// Undo/redo a single cell edit in a CDClient table.
class EditCellCommand : public QUndoCommand {
public:
    EditCellCommand(DbManager& db,
                    TableModel* model,
                    const QModelIndex& index,
                    const QString& old_value,
                    const QString& new_value,
                    QUndoCommand* parent = nullptr);

    void undo() override;
    void redo() override;

    // Merge consecutive edits on the same cell.
    bool mergeWith(const QUndoCommand* other) override;
    int id() const override { return 1; }

private:
    DbManager& db_;
    TableModel* model_;
    QPersistentModelIndex index_;
    QString old_value_;
    QString new_value_;
};

} // namespace cdclient_manager
