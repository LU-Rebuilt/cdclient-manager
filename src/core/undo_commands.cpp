#include "undo_commands.h"

namespace cdclient_manager {

EditCellCommand::EditCellCommand(TableModel* model, std::string table, int64_t rowid, std::string column,
                                 QVariant old_value, QVariant new_value)
    : model_(model)
    , table_(std::move(table))
    , rowid_(rowid)
    , column_(std::move(column))
    , old_value_(std::move(old_value))
    , new_value_(std::move(new_value)) {
    setText(QString("Edit %1.%2").arg(QString::fromStdString(table_), QString::fromStdString(column_)));
}

void EditCellCommand::undo() { write(old_value_); }

void EditCellCommand::redo() {
    if (written_) written_ = false;
    else write(new_value_);
}

void EditCellCommand::write(const QVariant& value) {
    try {
        model_->write_cell(table_, rowid_, column_, value);
    } catch (const DbError& e) {
        setObsolete(true);
        emit model_->edit_error(QString::fromUtf8(e.what()));
    }
}

} // namespace cdclient_manager
