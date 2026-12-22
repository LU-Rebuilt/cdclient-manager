#pragma once
// undo_commands.h — QUndoCommand subclasses for all editable operations.

#include "table_model.h"

#include <QUndoCommand>
#include <QVariant>
#include <string>

namespace cdclient_manager {

// Undo/redo a single cell edit in a CDClient table. Made after the edit was written, so
// pushing it writes nothing.
class EditCellCommand : public QUndoCommand {
public:
    EditCellCommand(TableModel* model, std::string table, int64_t rowid, std::string column,
                    QVariant old_value, QVariant new_value);

    void undo() override;
    void redo() override;

private:
    void write(const QVariant& value);

    TableModel* model_;
    std::string table_;
    int64_t rowid_;
    std::string column_;
    QVariant old_value_;  // invalid = NULL
    QVariant new_value_;
    bool written_ = true;
};

} // namespace cdclient_manager
