#pragma once
// locale_file.h — the client's locale.xml: names, descriptions and mission text, by phrase ID
// ("Objects_1727_name") and language.
//
// The reading and editing is lu-assets' (netdevil/common/locale); this adds the file itself,
// its backup and Qt's strings.

#include "db_manager.h"
#include "netdevil/common/locale/locale_file.h"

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

    // Phrase IDs with their texts by language, UTF-8.
    const std::map<std::string, std::map<std::string, std::string>>& phrases() const { return file_.phrases(); }

    // Change one text in memory; a null one takes it out. save() writes the file.
    void set(const QString& id, const QString& language, const QString& text);
    // The first time, a copy is made beside it: "locale.before-edits.xml". Throws DbError.
    void save();

    // The file as it is in memory; restore() goes back to an earlier one.
    const std::string& content() const { return file_.xml(); }
    void restore(const std::string& content) { file_ = lu::assets::LocaleFile(content); }

private:
    QString path_;
    lu::assets::LocaleFile file_;
    QStringList languages_;
};

// The copy made before the first edit, beside it.
QString backup_of_locale(const QString& path);
// The locale.xml that belongs to a database: beside it, or in ../locale as in the client. Empty: none.
QString locale_beside(const QString& database);

// The texts a row of a table can have: phrase ID = "<table>_<key>_<suffix>".
struct PhraseKind { const char *table, *suffix, *label; bool long_text; };
const std::vector<PhraseKind>& phrase_kinds();
QString phrase_id(const PhraseKind& kind, qlonglong key);

} // namespace cdclient_manager
