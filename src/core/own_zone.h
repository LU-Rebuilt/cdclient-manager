#pragma once
// own_zone.h — a zone of one's own, made from one of the game's: its files in a folder of their own,
// and its rows under a new number.

#include "editor.h"

namespace resource_manager {

// Zone numbers go over the network in 16 bits.
inline constexpr qlonglong kLastZone = 65535;

struct OwnZone {
    qlonglong from = 0, number = 0;
    QString name;            // as players see it
    QString folder;          // below res/maps/mods
    bool without_life = false;  // leaves out what spawners make: people, enemies, things to smash
};
// The files a zone is made of: where they are, and where they go for the new one ("res/...").
std::vector<std::pair<QString, QString>> files_of_zone(const QString& res, const QString& zone_name, qlonglong from, const OwnZone& to);
// Throws DbError.
void make_zone(Batch& batch, const QString& res, const OwnZone& zone);
qlonglong free_zone_number(DbManager& db);
// A folder name out of any name: "Pirate Cove!" is pirate_cove.
QString folder_name(const QString& name);

} // namespace resource_manager
