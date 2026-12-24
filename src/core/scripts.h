#pragma once
// scripts.h — the game's Lua scripts: what is there, what they use, who names them, and new ones.
//
// The database (ScriptComponent) and the zones (settings of placed objects) name scripts by paths
// like "scripts\ai\AG\L_X.lua", from the client's res folder. One is for the client, one for the
// server. The client has only some of the server's scripts, and the servers of today
// (DarkflameServer) do not run them: they have them written anew in C++.

#include "editor.h"
#include "lua_code.h"

#include <QByteArray>
#include <QMap>
#include <QSet>
#include <memory>
#include <optional>
#include <vector>

namespace resource_manager {

// A file as text, and back. Lines that were not changed keep their bytes and their line end;
// shipped files mix \r\n with \n and \r, and Lua counts each of them as one.
class ScriptText {
public:
    ScriptText() = default;
    explicit ScriptText(const QByteArray& bytes);
    const QString& text() const { return text_; }  // lines end with \n
    const QByteArray& bytes() const { return bytes_; }
    // Throws DbError for letters the file cannot hold. It is Windows-1252, or UTF-8 if it was that before.
    QByteArray with(const QString& changed) const;

private:
    struct Line { QString text; QByteArray end; };
    std::vector<Line> lines_;
    QByteArray bytes_, usual_end_ = "\r\n";
    QString text_;
    bool utf8_ = false;
};

// "Scripts\\AI\\x.lua" as "scripts/ai/x.lua", to compare paths. Empty: not a script.
QString script_key(const QString& path);

struct ScriptMatch { QString file; int line = 0; QString text; };

// What the game's scripts use, to look up and complete. Made from the files as they came with the
// client: what mods or this program put there does not count.
class ScriptIndex {
public:
    struct Fact {
        enum class Kind { Handler, Method, Field } kind = Kind::Handler;
        QString owner;       // Method: self (any object), GAMEOBJ, UI, …, or GetTimer(). Field: the handler
        QString name;
        int count = 0;       // how often
        int scripts = 0;     // in how many
        QStringList arguments, results;  // Method: names in {…} and after }. Handler: parameters
        QString example, file;           // a line, and where it is, from res/
        int line = 0;
        QString title() const;           // "self:PlayFXEffect"
    };
    // Reads every script, which takes a second or more. May run in another thread.
    static std::shared_ptr<const ScriptIndex> read(const QString& res);

    const std::vector<Fact>& facts() const { return facts_; }  // most used first
    const Fact* find(Fact::Kind kind, const QString& owner, const QString& name) const;
    const Fact* handler(const QString& name) const { return find(Fact::Kind::Handler, {}, name); }
    // Globals of the outermost level of a script and of those it needs.
    QSet<QString> globals(const LuaCode& code) const;
    std::vector<ScriptMatch> needing(const QString& key) const;  // the scripts with a require of it
    int scripts() const { return scripts_; }
    // Shipped scripts Lua cannot read, with the reason
    const QMap<QString, LuaCode::Problem>& broken() const { return broken_; }

private:
    struct File { QString file; QSet<QString> globals; std::vector<LuaCode::Require> requires_; };  // by key
    std::vector<Fact> facts_;
    QMap<QString, size_t> at_;
    QMap<QString, File> files_;  // by key
    QMap<QString, LuaCode::Problem> broken_;
    int scripts_ = 0;
};
// The owner a call counts under: "self" for any object.
QString script_owner(const QString& name);

struct ScriptProblem { int line; bool error; QString text; };
// index may be null: then only what Lua itself would say, and files that are not there.
std::vector<ScriptProblem> check_script(const QString& text, const QString& res, const ScriptIndex* index);

// What can stand at the cursor: `from` is where the word begins that it replaces.
struct Completion { qsizetype from = 0; QStringList words; };
Completion complete_script(const QString& text, qsizetype cursor, const ScriptIndex& index);

// Who names a script.
struct ScriptUse {
    QString script;           // script_key()
    bool server = false, client = false;  // what for; neither: it cannot be told
    std::string table;        // what names it: "Objects", "ZoneTable", or the table with the path
    qlonglong key = 0;
    int64_t rowid = 0;        // of the row with the path; 0: it is a zone's file
    QString where;
};
// Every text of the database that ends with .lua, in whatever column.
std::vector<ScriptUse> script_uses(DbManager& db);
// The settings of what stands in the zones, from all .lvl and .luz files. Takes some seconds; may
// run in another thread. zones: as zone_folders() gives them.
QMap<QString, qlonglong> zone_folders(DbManager& db);
std::vector<ScriptUse> zone_script_uses(const QString& res, const QMap<QString, qlonglong>& zones);

// Whether nothing on the client runs it, by who names it, else by its name.
bool only_for_server(const QString& file, const std::vector<ScriptUse>& uses);

// Every line with the text, whatever its case, at most `most`.
std::vector<ScriptMatch> find_in_scripts(const QString& res, const QString& text, size_t most = 1000);
// The files, "scripts/…" as they are spelled there.
QStringList script_files(const QString& res);

// The scripts of an object.
struct ObjectScripts {
    int64_t registry = 0;      // its row in ComponentsRegistry; 0: it has no script component
    qlonglong component = 0;
    int64_t row = 0;           // in ScriptComponent; 0: none
    QString server, client;
    bool shared = false;       // others use that row too
};
ObjectScripts scripts_of(DbManager& db, qlonglong object);
ObjectScripts scripts_of_zone(DbManager& db, qlonglong zone);  // without registry
// Gives the object the script, with a component of its own if others use the one it has. Throws DbError.
void attach_script(Batch& batch, qlonglong object, const QString& path, bool server);

struct ScriptTemplate { const char *title, *about; bool server; const char* text; };
const std::vector<ScriptTemplate>& script_templates();
// A new file scripts/mods/<name>.lua, given to the object if it is above 0. Returns its path from
// res/. Throws DbError, also when there is such a file.
QString new_script(Batch& batch, qlonglong object, const QString& name, const ScriptTemplate& from);

} // namespace resource_manager
