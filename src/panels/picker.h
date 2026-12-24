#pragma once
// picker.h — choose a row of a table by name or number.

#include "core/relations.h"

#include <QWidget>
#include <optional>

namespace resource_manager {

std::optional<qlonglong> pick(QWidget* parent, Names& names, const std::string& table, const std::string& key,
                              qlonglong current = -1);

} // namespace resource_manager
