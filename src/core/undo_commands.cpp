#include "undo_commands.h"

namespace cdclient_manager {

EditCellCommand::EditCellCommand(DbManager& db,
                                 TableModel* model,
                                 const QModelIndex& index,
                                 const QString& old_value,
                                 const QString& new_value,
                                 QUndoCommand* parent)
    : QUndoCommand(parent)
    , db_(db)
    , model_(model)
    , index_(index)
    , old_value_(old_value)
    , new_value_(new_value) {
    setText(QString("Edit %1").arg(
        model->headerData(index.column(), Qt::Horizontal).toString()));
}

void EditCellCommand::undo() {
    model_->setData(index_, old_value_, Qt::EditRole);
}

void EditCellCommand::redo() {
    model_->setData(index_, new_value_, Qt::EditRole);
}

bool EditCellCommand::mergeWith(const QUndoCommand* other) {
    if (other->id() != id()) return false;
    const auto* o = static_cast<const EditCellCommand*>(other);
    if (o->index_ != index_) return false;
    new_value_ = o->new_value_;
    return true;
}

} // namespace cdclient_manager
