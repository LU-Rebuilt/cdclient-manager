#pragma once
// client_unpack.h — an unpacked copy of a client whose files are still in packs.
//
// The game reads a file from its packs first and from the folders only if no pack has it, and a
// packed client checks files against versions/trunk.txt and fetches those that differ. So files of
// mods do nothing in it, or are replaced. In the copy, boot.cfg switches both off: USE_CATALOG=7:0
// and an empty MANIFESTFILE.

#include <QString>
#include <QStringList>
#include <functional>

namespace resource_manager {

struct PackedClient {
    QString root;    // has versions/ and client/
    QString client;  // has res/ and boot.cfg
    qint64 size = 0; // of the unpacked copy, as versions/trunk.txt has it, and what lies beside the packs
    int files = 0;
};
// folder: the client, or one above or below it. Throws DbError and says what is missing.
PackedClient find_packed_client(const QString& folder);

struct Unpacking {
    int unpacked = 0, copied = 0;
    QStringList missing;  // listed, and in no pack and no folder
    int other_languages = 0;  // the same, of languages that are not installed; the game does not need them
    QStringList damaged;  // written, but not what the list says
    int unnamed = 0;      // in a pack, but in no list: left out
    QString client;       // of the copy
};
// target: a folder that is not there yet, or empty. The client itself is only read. progress: false
// stops it, and what was made is taken away again. Throws DbError.
Unpacking unpack_client(const PackedClient& packed, const QString& target, const std::function<bool(int done, int of, const QString& now)>& progress = {});

// boot.cfg with one setting changed, or added.
QByteArray with_boot_setting(const QByteArray& boot, const QByteArray& name, const QByteArray& value);

} // namespace resource_manager
