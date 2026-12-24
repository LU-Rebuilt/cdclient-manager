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

#include "merge.h"

#include <set>

namespace cdclient_manager {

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

    bool empty() const { return rows.empty() && texts.empty(); }
};

// What changed between two databases, and between two locale.xml (either empty: no text).
// Throws DbError.
ModPackage make_package(const std::string& before, const std::string& after, const QString& text_before, const QString& text_after);

QByteArray write_package(const ModPackage& package);
ModPackage read_package(const QByteArray& json);  // throws DbError

// Databases in `folder` that plan_merge() can compare with `mine`: as it was before the packages,
// and with each of them.
struct Unpacked {
    std::string base;
    QString base_text;
    std::vector<MergeSource> sources;
    QStringList notes;  // what a package changes that is not in `mine`
};
Unpacked unpack(DbManager& mine, const LocaleFile* text, const std::vector<ModPackage>& packages, const QString& folder);

} // namespace cdclient_manager
