#pragma once
// server_migration.h — changes as a migration for DarkflameServer: a file for its
// migrations/cdserver folder, which the master server runs once on its CDServer.sqlite.
//
// The server reads such a file in its own way (dDatabase/MigrationRunner.cpp):
//   - the lines are joined without a line break, so a "--" comment would hide all the rest
//   - it is cut at every ';', also inside a text
//   - an error is only logged, and the file counts as done
//   - of two files with the same number before the first '_', only one is run
// So this has one statement per line, writes ';' and line breaks inside texts as char(), and
// can be run on a database that has the changes already.

#include "package.h"

namespace cdclient_manager {

QByteArray write_migration(const ModPackage& package);

// Why the server would not run a file of this path, or empty. Looks at the other files beside it.
QString migration_problem(const QString& path);
// The number for a new migration in a folder: above those there, from 1000 on, to stay clear of
// the server's own.
int next_migration(const QString& folder);

} // namespace cdclient_manager
