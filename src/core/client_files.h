#pragma once
// client_files.h — finds the client's own files (models, icons) for what the database names.

#include <QImage>
#include <QString>

namespace resource_manager {

// The client's res folder: the database's own, one beside it, or the one chosen before.
// Empty: none is known.
QString res_folder(const std::string& database);
void remember_res_folder(const QString& folder);
bool is_res_folder(const QString& folder);  // it has mesh/ and textures/

// Paths in the database: "mesh\\\\env\\\\x.nif" from res/, "..\\..\\textures\\ui\\x.dds" from textures/.
// Any slashes and case. Empty: there is no such file.
QString client_file(const QString& res, const QString& path);
QImage read_dds(const QString& path);  // null if it cannot be read

} // namespace resource_manager
