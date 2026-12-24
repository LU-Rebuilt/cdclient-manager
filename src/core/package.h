#pragma once
// package.h — a mod as one file: what it changes in the database and in the game text, with the
// values from before, so that it can be merged into a database with other changes in it.
//
// JSON, one entry for every row and text:
//   {"format": "cdclient-package", "format_version": 1, "name": ..., "version": ..., "author": ..., "about": ...,
//    "new_numbers": {"Objects": [30000]},
//    "tables": {"Objects": [
//       {"change": "add", "key": {"id": 30000}, "row": {"id": 30000, "name": "Golden Hat", ...}},
//       {"change": "edit", "key": {"id": 1727}, "cells": {"name": ["before", "after"]}},
//       {"change": "remove", "key": {"id": 5}, "row": {...}}]},
//    "text": {"Objects_30000_name": {"en_US": [null, "Golden Hat"]}}}
//
// With files for the client it is a .zip instead: package.json is the above, and the files are in it
// by their place in the client, "res/mesh/my_mod/hat.nif".

#include "merge.h"

#include <set>

namespace resource_manager {

class LocaleFile;

struct ModPackage {
    struct Cell { std::string column; QVariant before, after; };
    struct RowChange {
        MergeItem::Kind kind = MergeItem::Kind::Edit;
        std::string table;
        RowValues key;
        std::vector<Cell> cells;  // Edit
        RowValues row;            // Add, Remove
    };
    struct TextChange { QString phrase, language; QVariant before, after; };

    QString name, version, author, about;
    std::vector<RowChange> rows;
    std::vector<TextChange> texts;
    std::map<std::string, std::set<qlonglong>> new_numbers;  // by the table of the thing
    struct File { QString name; qint64 size = 0; };
    std::vector<File> files;  // in the .zip it was read from
    QStringList refused;      // files in it that may not go into a client, and why

    bool empty() const { return rows.empty() && texts.empty() && files.empty(); }
};

// What changed between two databases, and between two locale.xml (either empty: no text).
// Throws DbError.
ModPackage make_package(const std::string& before, const std::string& after, const QString& text_before, const QString& text_after);

QByteArray write_package(const ModPackage& package);
ModPackage read_package(const QByteArray& json);  // throws DbError

// The package with other numbers for its things, everywhere in it. source: a database with its
// changes, from unpack(); an edited cell alone does not always say what its number means.
ModPackage renumbered(const ModPackage& package, const Numbers& numbers, const std::string& source);

// files: the place in the client ("res/...") and the file to take. Without any, plain JSON.
void write_package_file(const QString& path, const ModPackage& package, const std::vector<std::pair<QString, QString>>& files);
ModPackage read_package_file(const QString& path);

// Files of the client that the changes name and nothing named before: models, icons, physics,
// scripts. Second: what those models use, their textures and animations; the game may have had them.
std::pair<QStringList, QStringList> files_named(const ModPackage& package, DbManager& before, const QString& res);

// Databases in `folder` that plan_merge() can compare with `mine`: as it was before the packages,
// and with each of them.
struct Unpacked {
    std::string base;
    QString base_text;
    std::vector<MergeSource> sources;
    Touched touched;    // by any of them
    QStringList notes;  // what a package changes that is not in `mine`
};
Unpacked unpack(DbManager& mine, const LocaleFile* text, const std::vector<ModPackage>& packages, const QString& folder);

} // namespace resource_manager
