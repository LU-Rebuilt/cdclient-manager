#pragma once
// locale_file.h — the client's locale.xml: names, descriptions and mission text, by phrase ID
// ("Objects_1727_name") and language.
//
// Only the phrases that are changed are touched; every other byte of the file stays.

#include "db_manager.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

namespace cdclient_manager {

class LocaleFile {
public:
    // Throws DbError.
    void load(const QString& path);
    bool is_loaded() const { return !path_.isEmpty(); }
    const QString& path() const { return path_; }

    const QStringList& languages() const { return languages_; }
    // A null QString: there is no such text. language: empty = the first one.
    QString text(const QString& id, const QString& language = {}) const;

    // Change one text in memory; a null one takes it out. save() writes the file.
    void set(const QString& id, const QString& language, const QString& text);
    // The first time, a copy is made beside it: "locale.before-edits.xml". Throws DbError.
    void save();

    const QByteArray& content() const { return content_; }
    void restore(const QByteArray& content);  // of an earlier content()

private:
    void index();

    QString path_;
    QByteArray content_;
    QStringList languages_;
    QHash<QString, QHash<QString, QString>> texts_;
};

// The texts a row of a table can have: phrase ID = "<table>_<key>_<suffix>".
struct PhraseKind { const char *table, *suffix, *label; bool long_text; };
const std::vector<PhraseKind>& phrase_kinds();
QString phrase_id(const PhraseKind& kind, qlonglong key);

} // namespace cdclient_manager
