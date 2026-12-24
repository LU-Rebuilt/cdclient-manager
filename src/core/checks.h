#pragma once
// checks.h — lists of what is missing: files, icons, texts, goods in shops, ways to get an item.
// The original game has many of these too, so what is new since the backup comes first.

#include "lists.h"

#include <set>

namespace resource_manager {

ListRows find_missing_files(DbManager& db, Names& names);
ListRows find_missing_icons(DbManager& db, Names& names);
ListRows find_missing_texts(DbManager& db, Names& names);
ListRows find_nameless(DbManager& db, Names& names);
ListRows find_empty_shops(DbManager& db, Names& names);
ListRows find_unobtainable(DbManager& db, Names& names);

// Every object that something in the database gives: the same places as item_sources().
std::set<qlonglong> obtainable(DbManager& db);

// The files below a folder, lower case with "/" between the parts, and a path of the database in
// the same form, without what goes before res/.
std::set<QString> files_in(const QString& folder);
QString normal_path(const QString& path);

} // namespace resource_manager
