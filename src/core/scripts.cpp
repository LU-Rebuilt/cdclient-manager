#include "scripts.h"
#include "client_files.h"
#include "client_mods.h"
#include "goods.h"
#include "model_animations.h"
#include "relations.h"

#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/lvl/lvl_reader.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringDecoder>
#include <algorithm>
#include <functional>
#include <map>

namespace resource_manager {

// --- Text ---

namespace {

// The five bytes Windows-1252 leaves out stay what they are, so that every file can be written back
const char16_t kHigh[] = u"€\u0081‚ƒ„…†‡ˆ‰Š‹Œ\u008DŽ\u008F\u0090‘’“”•–—˜™š›œ\u009DžŸ";

QString from_1252(QByteArrayView bytes) {
    QString out = QString::fromLatin1(bytes);
    for (QChar& c : out)
        if (c >= QChar(0x80) && c < QChar(0xA0)) c = kHigh[c.unicode() - 0x80];
    return out;
}

QByteArray to_1252(const QString& text, size_t line) {
    QByteArray out(text.size(), 0);
    for (qsizetype i = 0; i < text.size(); ++i) {
        const char16_t c = text[i].unicode();
        const char16_t* high = std::find(kHigh, kHigh + 32, c);
        if (high != kHigh + 32) out[i] = static_cast<char>(0x80 + (high - kHigh));
        else if (c < 0x100) out[i] = static_cast<char>(c);
        else throw DbError(QString("'%1' in line %2 is not a letter that scripts can have (Windows-1252).").arg(text[i]).arg(line).toStdString());
    }
    return out;
}

QByteArray content(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString scripts_folder(const QString& res) { return res.isEmpty() ? QString() : nif_viewer::foundFile(res, "scripts"); }

} // namespace

ScriptText::ScriptText(const QByteArray& bytes) : bytes_(bytes) {
    if (std::any_of(bytes.begin(), bytes.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; })) {
        QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
        [[maybe_unused]] const QString all = decoder(bytes);
        utf8_ = !decoder.hasError();
    }
    auto text_of = [&](QByteArrayView b) {
        if (!utf8_) return from_1252(b);
        QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
        return QString(decoder(b));
    };
    std::map<QByteArray, int> ends;
    qsizetype from = 0;
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        const char c = bytes[i];
        if (c != '\n' && c != '\r') continue;
        const bool two = i + 1 < bytes.size() && (bytes[i + 1] == '\n' || bytes[i + 1] == '\r') && bytes[i + 1] != c;
        const QByteArray end = bytes.mid(i, two ? 2 : 1);
        lines_.push_back({text_of(QByteArrayView(bytes).sliced(from, i - from)), end});
        ++ends[end];
        i += two;
        from = i + 1;
    }
    lines_.push_back({text_of(QByteArrayView(bytes).sliced(from)), {}});
    int most = 0;
    for (const auto& [end, count] : ends)
        if (count > most) {
            most = count;
            usual_end_ = end;
        }
    for (size_t i = 0; i < lines_.size(); ++i) text_ += (i ? "\n" : "") + lines_[i].text;
}

QByteArray ScriptText::with(const QString& changed) const {
    if (changed == text_) return bytes_;
    const QStringList now = changed.split('\n');
    const size_t n = static_cast<size_t>(now.size()), old = lines_.size();
    // Which old line each new one was: the same ones at both ends, then the longest run in common
    std::vector<int> was(n, -1);
    size_t top = 0, below = 0;
    while (top < n && top < old && now[static_cast<qsizetype>(top)] == lines_[top].text) was[top] = static_cast<int>(top), ++top;
    while (below < n - top && below < old - top && now[static_cast<qsizetype>(n - 1 - below)] == lines_[old - 1 - below].text) {
        was[n - 1 - below] = static_cast<int>(old - 1 - below);
        ++below;
    }
    const size_t a = n - top - below, b = old - top - below;
    if (a && b && a * b < 25'000'000) {
        std::vector<int> best((a + 1) * (b + 1), 0);
        auto at = [&](size_t i, size_t j) -> int& { return best[i * (b + 1) + j]; };
        auto same = [&](size_t i, size_t j) { return now[static_cast<qsizetype>(top + i)] == lines_[top + j].text; };
        for (size_t i = a; i-- > 0;)
            for (size_t j = b; j-- > 0;) at(i, j) = same(i, j) ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
        for (size_t i = 0, j = 0; i < a && j < b;) {
            if (same(i, j)) was[top + i++] = static_cast<int>(top + j++);
            else if (at(i + 1, j) >= at(i, j + 1)) ++i;
            else ++j;
        }
    }
    // The next old line that is still there, seen from each new one
    std::vector<int> next(n + 1, static_cast<int>(old));
    for (size_t i = n; i-- > 0;) next[i] = was[i] >= 0 ? was[i] : next[i + 1];
    QByteArray out;
    int last = -1;
    for (size_t i = 0; i < n; ++i) {
        const QString& line = now[static_cast<qsizetype>(i)];
        out += utf8_ ? line.toUtf8() : to_1252(line, i + 1);
        if (i + 1 == n) break;
        // A line that was edited keeps its end as well; one put between others gets the usual
        const int from = was[i] >= 0 ? was[i] : last + 1 < next[i] ? last + 1 : -1;
        const QByteArray end = from >= 0 ? lines_[static_cast<size_t>(from)].end : QByteArray();
        out += end.isEmpty() ? usual_end_ : end;
        last = std::max(last, from);
    }
    return out;
}

QString script_key(const QString& path) {
    QString key = path.trimmed().toLower().replace('\\', '/');
    if (!key.endsWith(".lua")) return {};
    QStringList parts = key.split('/', Qt::SkipEmptyParts);
    while (!parts.isEmpty() && (parts.first() == ".." || parts.first() == ".")) parts.removeFirst();
    if (parts.size() > 1 && parts.first() == "res") parts.removeFirst();
    return parts.join('/');
}

QStringList script_files(const QString& res) {
    QStringList out;
    const QString folder = scripts_folder(res);
    if (folder.isEmpty()) return out;
    for (QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
        if (const QString path = it.next(); path.endsWith(".lua", Qt::CaseInsensitive)) out << path.mid(res.size() + 1);
    std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return out;
}

// --- What scripts use ---

QString script_owner(const QString& name) {
    if (name.endsWith("()")) return name == "GetTimer()" ? name : "self";
    const bool big = name.size() > 1 && std::all_of(name.begin(), name.end(), [](QChar c) { return c.isUpper() || c == '_'; });
    return big ? name : "self";
}

namespace {

// Functions the game calls: onUse, and notifyDie for what SendLuaNotificationRequest asked for
bool is_handler(const QString& name) {
    const qsizetype after = name.startsWith("on") ? 2 : name.startsWith("notify") ? 6 : 0;
    return after && name.size() > after && name[after].isUpper();
}

QString fact_key(ScriptIndex::Fact::Kind kind, const QString& owner, const QString& name) { return QString("%1 %2 %3").arg(static_cast<int>(kind)).arg(owner, name); }

QString require_key(QString name) {  // as Lua looks: dots are folders too
    name.replace('.', '/');
    return script_key("scripts/" + name + ".lua");
}

void add_each(QStringList& to, const QStringList& from) {
    for (const QString& s : from)
        if (!to.contains(s)) to << s;
}

} // namespace

QString ScriptIndex::Fact::title() const {
    if (kind == Kind::Handler) return name;
    if (kind == Kind::Field) return QString("%1: msg.%2").arg(owner, name);
    return owner + ":" + name;
}

const ScriptIndex::Fact* ScriptIndex::find(Fact::Kind kind, const QString& owner, const QString& name) const {
    const auto it = at_.find(fact_key(kind, owner, name));
    return it == at_.end() ? nullptr : &facts_[*it];
}

QSet<QString> ScriptIndex::globals(const LuaCode& code) const {
    QSet<QString> out, seen;
    for (const auto& g : code.globals)
        if (g.set && g.function < 0) out.insert(g.name);
    QStringList todo;
    for (const auto& r : code.requires_) todo << require_key(r.name);
    while (!todo.isEmpty()) {
        const QString key = todo.takeLast();
        const auto file = files_.find(key);
        if (seen.contains(key) || file == files_.end()) continue;
        seen.insert(key);
        out += file->globals;
        for (const auto& r : file->requires_) todo << r.name;
    }
    return out;
}

std::vector<ScriptMatch> ScriptIndex::needing(const QString& key) const {
    std::vector<ScriptMatch> out;
    for (const File& f : files_)
        for (const auto& r : f.requires_)
            if (r.name == key) out.push_back({f.file, r.line, {}});
    return out;
}

std::shared_ptr<const ScriptIndex> ScriptIndex::read(const QString& res) {
    auto out = std::make_shared<ScriptIndex>();
    if (res.isEmpty()) return out;
    // Not what mods or this program put there; of what they replaced, the client's own
    const QString client = QFileInfo(res).absolutePath();
    QSet<QString> ours;
    if (QFileInfo::exists(client + "/client_mods/state.json"))
        try {
            const ClientMods mods(client);
            for (const auto& m : mods.mods())
                for (auto f = m.files.begin(); f != m.files.end(); ++f) ours.insert(f.key().toLower());
        } catch (const DbError&) {}
    std::map<QString, Fact> all;
    std::map<QString, QString> last_in;  // the script that was counted last
    for (const QString& file : script_files(res)) {
        QString path = res + "/" + file;
        if (ours.contains("res/" + file.toLower())) path = client + "/client_mods/original/res/" + file.toLower();
        else if (file.startsWith("scripts/mods/", Qt::CaseInsensitive)) continue;
        if (!QFileInfo(path).isFile()) continue;
        ++out->scripts_;
        const ScriptText source(content(path));
        const LuaCode code = read_lua(source.text());
        if (code.error) out->broken_[file] = *code.error;
        const QStringList lines = source.text().split('\n');
        const bool client_side = file.contains("client", Qt::CaseInsensitive);
        auto count = [&](Fact::Kind kind, const QString& owner, const QString& name, int line) -> Fact& {
            const QString key = fact_key(kind, owner, name);
            Fact& f = all[key];
            f.kind = kind;
            f.owner = owner;
            f.name = name;
            ++f.count;
            QString& last = last_in[key];
            if (last != file) ++f.scripts;
            last = file;
            // One for the client is of more use
            if (f.example.isEmpty() || (client_side && !f.file.contains("client", Qt::CaseInsensitive))) {
                f.example = lines.value(line - 1).simplified();
                f.file = file;
                f.line = line;
            }
            return f;
        };
        for (const auto& f : code.functions)
            if (f.global && is_handler(f.name)) {
                Fact& fact = count(Fact::Kind::Handler, {}, f.name, f.line);
                if (f.parameters.size() > fact.arguments.size()) fact.arguments = f.parameters;
            }
        for (const auto& c : code.calls) {
            if (c.owner == "string" || c.owner == "table") continue;
            Fact& fact = count(Fact::Kind::Method, script_owner(c.owner), c.name, c.line);
            add_each(fact.arguments, c.arguments);
            add_each(fact.results, c.results);
        }
        for (const auto& f : code.fields)
            if (is_handler(f.handler)) count(Fact::Kind::Field, f.handler, f.name, f.line);
        File& info = out->files_[script_key(file)];
        for (const auto& g : code.globals)
            if (g.set && g.function < 0) info.globals.insert(g.name);
        for (const auto& r : code.requires_) info.requires_.push_back({require_key(r.name), r.line});
        info.file = file;
    }
    for (auto& [key, fact] : all) out->facts_.push_back(std::move(fact));
    std::stable_sort(out->facts_.begin(), out->facts_.end(), [](const Fact& a, const Fact& b) { return a.count > b.count; });
    for (size_t i = 0; i < out->facts_.size(); ++i) out->at_[fact_key(out->facts_[i].kind, out->facts_[i].owner, out->facts_[i].name)] = i;
    return out;
}

// --- Checks ---

namespace {

int distance(const QString& a, const QString& b) {
    std::vector<int> row(static_cast<size_t>(b.size()) + 1);
    for (size_t j = 0; j < row.size(); ++j) row[j] = static_cast<int>(j);
    for (qsizetype i = 1; i <= a.size(); ++i) {
        int corner = std::exchange(row[0], static_cast<int>(i));
        for (size_t j = 1; j < row.size(); ++j) {
            const int above = row[j];
            row[j] = std::min({above + 1, row[j - 1] + 1, corner + (a[i - 1].toLower() != b[static_cast<qsizetype>(j) - 1].toLower())});
            corner = above;
        }
    }
    return row.back();
}

// The most used one among the nearest, at most `most` letters away
QString nearest(const ScriptIndex& index, ScriptIndex::Fact::Kind kind, const QString& owner, const QString& name, int most) {
    QString best;
    int least = most + 1;
    for (const auto& f : index.facts())
        if (f.kind == kind && f.owner == owner && std::abs(f.name.size() - name.size()) <= most && f.name != name)
            if (const int d = distance(f.name, name); d < least) {
                least = d;
                best = f.name;
            }
    return best;
}

} // namespace

std::vector<ScriptProblem> check_script(const QString& text, const QString& res, const ScriptIndex* index) {
    std::vector<ScriptProblem> out;
    const LuaCode code = read_lua(text);
    if (code.error) out.push_back({code.error->line, true, code.error->text});
    if (!res.isEmpty())
        for (const auto& r : code.requires_)
            if (const QString key = require_key(r.name); client_file(res, key).isEmpty())
                out.push_back({r.line, false, QString("%1 is not among the client's files%2.").arg(key, key.contains("server") ? "; the client does not have all scripts of the server" : "")});
    if (index && index->scripts()) {
        using Kind = ScriptIndex::Fact::Kind;
        QSet<QString> own;
        for (const auto& f : code.functions) own.insert(f.name.section(':', -1).section('.', -1));
        for (const auto& f : code.functions) {
            if (!f.global || index->handler(f.name)) continue;
            // "OnUse" is never called either
            const bool looks = is_handler(f.name) || (is_handler(f.name.left(1).toLower() + f.name.mid(1)) && !nearest(*index, Kind::Handler, {}, f.name, 0).isEmpty());
            if (!looks) continue;
            const QString near = nearest(*index, Kind::Handler, {}, f.name, f.name.size() > 9 ? 3 : 2);
            if (f.name.startsWith("notify") && near.isEmpty()) continue;  // names of one's own are possible
            out.push_back({f.line, false, QString("No script of the game has a function %1, so the game may never call it.%2").arg(f.name, near.isEmpty() ? QString() : QString(" Did you mean %1?").arg(near))});
        }
        QSet<QString> said;
        for (const auto& c : code.calls) {
            const QString owner = script_owner(c.owner);
            if (own.contains(c.name) || c.name.size() < 5 || said.contains(owner + c.name) || index->find(Kind::Method, owner, c.name)) continue;
            const QString near = nearest(*index, Kind::Method, owner, c.name, 2);
            if (near.isEmpty()) continue;  // the client has more than its scripts use
            said.insert(owner + c.name);
            out.push_back({c.line, false, QString("No script of the game uses %1. Did you mean %2?").arg(c.name, near)});
        }
        // Set in one function and used in no other: nobody shares it
        const QSet<QString> known = index->globals(code);
        QMap<QString, std::pair<int, int>> only;  // where it is set first, and the function; -2: several
        for (const auto& g : code.globals)
            if (g.set && g.function >= 0 && !known.contains(g.name) && !only.contains(g.name)) only[g.name] = {g.line, g.function};
        for (const auto& f : code.functions) only.remove(f.name);
        for (const auto& g : code.globals)
            if (auto it = only.find(g.name); it != only.end() && it->second != g.function) it->second = -2;
        if (!code.error)  // else the rest of the file was not seen
            for (auto it = only.begin(); it != only.end(); ++it)
                if (it->second >= 0) out.push_back({it->first, false, QString("%1 is global: it is not only in this function. Is 'local' missing?").arg(it.key())});
    }
    std::stable_sort(out.begin(), out.end(), [](const ScriptProblem& a, const ScriptProblem& b) { return a.line < b.line; });
    return out;
}

// --- Completion ---

Completion complete_script(const QString& text, qsizetype cursor, const ScriptIndex& index) {
    using Kind = ScriptIndex::Fact::Kind;
    Completion out{cursor, {}};
    // The words before the cursor, without comments. Inside a text or a comment there is nothing
    std::vector<LuaToken> before;
    LuaLexer lexer{QStringView(text).left(cursor)};
    while (true) {
        const LuaToken t = lexer.next();
        if (t.kind == LuaToken::Kind::End) break;
        const bool touches = t.at + t.length == cursor;
        if (t.kind == LuaToken::Kind::Comment && touches) return out;
        if (!t.error.isEmpty() && t.kind == LuaToken::Kind::String) return out;
        if (t.kind != LuaToken::Kind::Comment) before.push_back(t);
    }
    auto word = [&](size_t back) { return back < before.size() ? text.mid(before[before.size() - 1 - back].at, before[before.size() - 1 - back].length) : QString(); };
    QString typed;
    if (!before.empty() && before.back().at + before.back().length == cursor && (before.back().kind == LuaToken::Kind::Name || before.back().kind == LuaToken::Kind::Keyword)) {
        typed = word(0);
        out.from = before.back().at;
        before.pop_back();
    }
    auto offer = [&](const QStringList& words) {
        for (const QString& w : words)
            if (w.startsWith(typed, Qt::CaseInsensitive) && w != typed && !out.words.contains(w)) out.words << w;
    };
    auto names = [&](Kind kind, const QString& owner) {
        QStringList list;
        for (const auto& f : index.facts())
            if (f.kind == kind && f.owner == owner) list << f.name;
        return list;
    };
    // The function around, by its line in the text: everything before was read already
    auto around = [&] {
        for (size_t i = before.size(); i-- > 0;)
            if (i > 0 && before[i].kind == LuaToken::Kind::Name && QStringView(text).mid(before[i - 1].at, before[i - 1].length) == u"function")
                if (const QString n = text.mid(before[i].at, before[i].length); is_handler(n)) return n;
        return QString();
    };
    if (word(0) == ":") {
        offer(names(Kind::Method, script_owner(word(1) == ")" ? "GetTimer()" : word(1))));
        if (word(1) == ")") {  // what the call before gives; only the timer has methods of its own
            size_t i = before.size() - 1, depth = 0;
            while (i-- > 0) {
                const QString w = text.mid(before[i].at, before[i].length);
                if (w == ")") ++depth;
                if (w == "(" && --depth == 0) break;
            }
            if (i == 0 || i >= before.size() || text.mid(before[i - 1].at, before[i - 1].length) != "GetTimer") {
                out.words.clear();
                offer(names(Kind::Method, "self"));
            }
        }
    } else if (word(0) == ".") {
        if (word(1) == "msg") offer(names(Kind::Field, around()));
        else if (word(1) == "string") offer({"byte", "char", "find", "format", "gmatch", "gsub", "len", "lower", "match", "rep", "reverse", "sub", "upper"});
        else if (word(1) == "table") offer({"concat", "getn", "insert", "maxn", "remove", "sort"});
        else if (word(1) == "math") offer({"abs", "ceil", "cos", "floor", "fmod", "max", "min", "pi", "pow", "random", "randomseed", "sin", "sqrt"});
        else if (word(1) == "}" || word(1) == ")") {  // self:GetPosition().
            size_t i = before.size() - 1, depth = 0;
            while (i-- > 0) {
                const QString w = text.mid(before[i].at, before[i].length);
                if (w == ")" || w == "}") ++depth;
                if ((w == "(" || w == "{") && --depth == 0) break;
            }
            if (i < before.size() && i >= 2)
                for (const auto& f : index.facts())
                    if (f.kind == Kind::Method && f.name == text.mid(before[i - 1].at, before[i - 1].length)) offer(f.results);
        }
    } else if (word(0) == "function") {
        QStringList list;
        for (const auto& f : index.facts())
            if (f.kind == Kind::Handler) list << f.name + "(" + (f.arguments.size() > 1 ? "self, msg" : "self") + ")";
        offer(list);
    } else {
        // self:PlayFXEffect{ na
        size_t depth = 0;
        for (size_t i = before.size(); i-- > 0;) {
            const QString w = text.mid(before[i].at, before[i].length);
            if (w == "}" || w == ")") ++depth;
            if (w != "{" && w != "(") continue;
            if (depth) {
                --depth;
                continue;
            }
            const QString last = word(0);
            if (w == "{" && i >= 2 && (last == "{" || last == ",") && text.mid(before[i - 2].at, before[i - 2].length) == ":")
                for (const auto& f : index.facts())
                    if (f.kind == Kind::Method && f.name == text.mid(before[i - 1].at, before[i - 1].length)) offer(f.arguments);
            break;
        }
        if (typed.size() >= 2) {
            QStringList list{"self", "msg", "GAMEOBJ", "LEVEL", "UI", "RESMGR", "CAMERA", "SOUND", "Localize", "require", "print", "tostring", "tonumber", "pairs", "ipairs", "math", "string", "table",
                             "local", "function", "return", "then", "else", "elseif", "end", "while", "repeat", "until", "break", "true", "false", "nil"};
            // Names of this file
            for (const LuaToken& t : before)
                if (t.kind == LuaToken::Kind::Name) list << text.mid(t.at, t.length);
            offer(list);
        }
    }
    return out;
}

// --- Who names a script ---

static bool zones_have_scripts(DbManager& db) {
    const auto columns = db.has_table("ZoneTable") ? db.column_names("ZoneTable") : std::vector<std::string>();
    return std::find(columns.begin(), columns.end(), "scriptID") != columns.end();
}

std::vector<ScriptUse> script_uses(DbManager& db) {
    std::vector<ScriptUse> out;
    if (!db.is_open()) return out;
    // Owners of ScriptComponent rows
    std::map<qlonglong, std::vector<std::pair<std::string, qlonglong>>> owners;
    if (db.has_table("ComponentsRegistry"))
        db.query("SELECT DISTINCT component_id, id FROM ComponentsRegistry WHERE component_type=5 ORDER BY id;",
                 [&](sqlite3_stmt* s) { owners[sqlite3_column_int64(s, 0)].emplace_back("Objects", sqlite3_column_int64(s, 1)); });
    if (zones_have_scripts(db))
        db.query("SELECT scriptID, zoneID FROM ZoneTable WHERE scriptID > 0;",
                 [&](sqlite3_stmt* s) { owners[sqlite3_column_int64(s, 0)].emplace_back("ZoneTable", sqlite3_column_int64(s, 1)); });
    for (const std::string& table : db.table_names()) {
        if (table.starts_with("_")) continue;  // of this program
        std::vector<std::string> texts;
        for (const ColumnInfo& c : db.columns(table))
            if (c.kind == ColumnInfo::Kind::Text) texts.push_back(c.name);
        if (texts.empty()) continue;
        std::string columns, where;
        for (const std::string& c : texts) {
            columns += ", " + DbManager::quoted(c);
            where += (where.empty() ? "" : " OR ") + DbManager::quoted(c) + " LIKE '%.lua%'";
        }
        const bool scripts = table == "ScriptComponent";
        db.query("SELECT rowid, " + std::string(scripts ? "id" : "0") + columns + " FROM " + DbManager::quoted(table) + " WHERE " + where + ";", [&](sqlite3_stmt* s) {
            for (size_t i = 0; i < texts.size(); ++i) {
                const QString key = script_key(db.text(s, static_cast<int>(i) + 2));
                if (key.isEmpty()) continue;
                ScriptUse use{key, texts[i] == "script_name", texts[i] == "client_script_name", table, sqlite3_column_int64(s, 1), sqlite3_column_int64(s, 0),
                              QString::fromStdString(table + "." + texts[i])};
                const auto of = owners.find(use.key);
                if (!scripts || of == owners.end()) {
                    out.push_back(use);
                    continue;
                }
                for (const auto& [owner, number] : of->second) {
                    use.table = owner;
                    use.key = number;
                    out.push_back(use);
                }
            }
        });
    }
    return out;
}

QMap<QString, qlonglong> zone_folders(DbManager& db) {
    QMap<QString, qlonglong> out;
    if (db.is_open() && db.has_table("ZoneTable"))
        db.query("SELECT zoneID, zoneName FROM ZoneTable WHERE zoneName LIKE '%.luz' ORDER BY zoneID DESC;", [&](sqlite3_stmt* s) {
            const QStringList parts = db.text(s, 1).trimmed().toLower().replace('\\', '/').split('/', Qt::SkipEmptyParts);
            out["maps/" + parts.mid(0, parts.size() - 1).join('/')] = sqlite3_column_int64(s, 0);
        });
    return out;
}

std::vector<ScriptUse> zone_script_uses(const QString& res, const QMap<QString, qlonglong>& zones) {
    std::vector<ScriptUse> out;
    const QString maps = res.isEmpty() ? QString() : nif_viewer::foundFile(res, "maps");
    if (maps.isEmpty()) return out;
    for (QDirIterator it(maps, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
        const QString path = it.next(), file = path.mid(res.size() + 1);
        const bool scene = path.endsWith(".lvl", Qt::CaseInsensitive);
        if (!scene && !path.endsWith(".luz", Qt::CaseInsensitive)) continue;
        auto look = [&](const std::string& name, const std::string& value, const QString& where) {
            const QString key = script_key(QString::fromStdString(value));
            if (key.isEmpty()) return;
            const QString setting = QString::fromStdString(name);
            const bool client = setting.contains("client", Qt::CaseInsensitive), server = setting.contains("server", Qt::CaseInsensitive);
            out.push_back({key, server, client, "ZoneTable", zones.value(QFileInfo(file).path().toLower()), 0, QString("%1, %2: %3").arg(file, where, setting)});
        };
        try {
            const auto bytes = nif_viewer::bytesOf(path);
            if (scene) {
                for (const auto& o : lu::assets::lvl_parse(bytes).objects)
                    for (const auto& e : o.config) look(e.key, e.raw_value, QString("object %1").arg(o.lot));
            } else {
                for (const auto& p : lu::assets::luz_parse(bytes).paths)
                    for (const auto& w : p.waypoints)
                        for (const auto& [name, value] : w.config) look(name, value.substr(value.find(':') + 1), "path " + QString::fromStdString(p.name));  // "0:scripts\\..."
            }
        } catch (const std::exception&) {}  // the zone's own page says what is wrong with it
    }
    return out;
}

bool only_for_server(const QString& file, const std::vector<ScriptUse>& uses) {
    const QString key = script_key(file);
    bool server = false;
    for (const ScriptUse& u : uses) {
        if (u.script != key) continue;
        if (!u.server) return false;
        server = true;
    }
    return server || (key.contains("server") && !key.contains("client"));
}

std::vector<ScriptMatch> find_in_scripts(const QString& res, const QString& text, size_t most) {
    std::vector<ScriptMatch> out;
    if (text.isEmpty()) return out;
    for (const QString& file : script_files(res)) {
        const QByteArray bytes = content(res + "/" + file);
        if (!QString::fromLatin1(bytes).contains(text, Qt::CaseInsensitive) && !ScriptText(bytes).text().contains(text, Qt::CaseInsensitive)) continue;
        const QStringList lines = ScriptText(bytes).text().split('\n');
        for (qsizetype i = 0; i < lines.size(); ++i)
            if (lines[i].contains(text, Qt::CaseInsensitive)) {
                out.push_back({file, static_cast<int>(i) + 1, lines[i].simplified()});
                if (out.size() == most) return out;
            }
    }
    return out;
}

// --- Scripts of an object ---

static void read_component(DbManager& db, ObjectScripts& out) {
    db.query("SELECT rowid, script_name, client_script_name FROM ScriptComponent WHERE id=? LIMIT 1;", [&](sqlite3_stmt* s) {
        out.row = sqlite3_column_int64(s, 0);
        out.server = db.text(s, 1);
        out.client = db.text(s, 2);
    }, {out.component});
}

ObjectScripts scripts_of_zone(DbManager& db, qlonglong zone) {
    ObjectScripts out;
    if (!db.is_open() || !zones_have_scripts(db) || !db.has_table("ScriptComponent")) return out;
    out.component = db.first("SELECT scriptID FROM ZoneTable WHERE zoneID=? LIMIT 1;", {zone}).toLongLong();
    if (out.component > 0) read_component(db, out);
    return out;
}

ObjectScripts scripts_of(DbManager& db, qlonglong object) {
    ObjectScripts out;
    if (!db.is_open() || !db.has_table("ComponentsRegistry") || !db.has_table("ScriptComponent")) return out;
    db.query("SELECT rowid, component_id FROM ComponentsRegistry WHERE id=? AND component_type=5 LIMIT 1;", [&](sqlite3_stmt* s) {
        out.registry = sqlite3_column_int64(s, 0);
        out.component = sqlite3_column_int64(s, 1);
    }, {object});
    if (!out.registry || out.component <= 0) return out;
    read_component(db, out);
    out.shared = db.first("SELECT COUNT(DISTINCT id) FROM ComponentsRegistry WHERE component_type=5 AND component_id=?;", {out.component}).toInt() > 1;
    if (zones_have_scripts(db)) out.shared |= db.first("SELECT COUNT(*) FROM ZoneTable WHERE scriptID=?;", {out.component}).toInt() > 0;
    return out;
}

void attach_script(Batch& b, qlonglong object, const QString& path, bool server) {
    DbManager& db = b.db;
    if (!db.first("SELECT 1 FROM Objects WHERE id=? LIMIT 1;", {object}).isValid()) throw DbError("There is no object " + std::to_string(object) + ".");
    const std::string column = server ? "script_name" : "client_script_name";
    QString value = path;
    value.replace('/', '\\');  // as in the game's own rows
    const ObjectScripts has = scripts_of(db, object);
    if (has.row && !has.shared) return b.set("ScriptComponent", has.row, column, value);
    const qlonglong id = std::max<qlonglong>(db.first("SELECT MAX(id) FROM ScriptComponent;").toLongLong(), 0) + 1;
    // The other script stays
    if (has.row) b.duplicate("ScriptComponent", has.row, {{"id", id}, {column, value}});
    else b.insert("ScriptComponent", {{"id", id}, {column, value}});
    if (has.registry) b.set("ComponentsRegistry", has.registry, "component_id", id);
    else b.insert("ComponentsRegistry", {{"id", object}, {"component_type", 5}, {"component_id", id}});
}

// --- New ones ---

const std::vector<ScriptTemplate>& script_templates() {
    // After the game's own: 02_client/Map/NT/L_NT_SLEEPING_GUARD_CLIENT, client/ai/FV/L_NPC_BRICK_FURY,
    // 02_client/Map/AM/L_WANDERING_VENDOR_CLIENT, 02_client/Map/njhub/L_FLAME_JET_CLIENT
    static const std::vector<ScriptTemplate> list = {
        {"Says something when used", "The player can click it. A speech bubble appears above it", false,
R"(-- Says something when a player uses it

local TEXTS = { "Hello!", "Nice weather today." }

-- 14 makes it something that can be used
function onGetPriorityPickListType(self, msg)
	local myPriority = 0.8

	if myPriority > msg.fCurrentPickTypePriority then
		msg.fCurrentPickTypePriority = myPriority
		msg.ePickType = 14
	end

	return msg
end

function onClientUse(self, msg)
	self:DisplayChatBubble{wsText = TEXTS[math.random(1, #TEXTS)]}
	GAMEOBJ:GetTimer():AddTimerWithCancel(1, "used", self)
end

-- Lets the player use something again
function onTimerDone(self, msg)
	if msg.name == "used" then
		local player = GAMEOBJ:GetObjectByID(GAMEOBJ:GetLocalCharID())
		player:TerminateInteraction{type = "fromInteraction", ObjIDTerminator = self}
	end
end
)"},
        {"Reacts when a player comes near", "Says something to the player who comes closer than a distance", false,
R"(-- Says something when the player comes near

local DISTANCE = 30
local TEXTS = { "Hello!", "Come closer!" }

function onStartup(self)
	self:SetProximityRadius{radius = DISTANCE, name = "near"}
end

function onProximityUpdate(self, msg)
	-- only for the player at this computer
	if msg.name ~= "near" or msg.objId:GetID() ~= GAMEOBJ:GetLocalCharID() then return end

	if msg.status == "ENTER" then
		self:DisplayChatBubble{wsText = TEXTS[math.random(1, #TEXTS)]}
	elseif msg.status == "LEAVE" then
		-- the player went away
	end
end
)"},
        {"Does something every few seconds", "A timer that starts again each time; here it plays an animation", false,
R"(-- Plays an animation every few seconds

local SECONDS = 10

function onStartup(self)
	GAMEOBJ:GetTimer():AddTimerWithCancel(SECONDS, "again", self)
end

function onTimerDone(self, msg)
	if msg.name == "again" then
		-- a name from the Animations tab of the object
		self:PlayAnimation{animationID = "interact"}
		GAMEOBJ:GetTimer():AddTimerWithCancel(SECONDS, "again", self)
	end
end
)"},
        {"Shows an effect", "Starts an effect on it as soon as it can be seen", false,
R"(-- Shows an effect on the object. StopFXEffect{name = "myEffect"} ends it

-- effectID and effectType of a row in the table BehaviorEffect
local EFFECT = 384
local TYPE = "water"

function onRenderComponentReady(self, msg)
	self:PlayFXEffect{name = "myEffect", effectID = EFFECT, effectType = TYPE}
end
)"},
        {"Empty", "Only the function that runs first", false,
R"(function onStartup(self)
end
)"},
        {"For the server: when used", "Only for servers that run Lua. DarkflameServer does not: its scripts are C++", true,
R"(-- Runs on the server when a player uses the object

function onUse(self, msg)
	local player = msg.user
	self:PlayFXEffect{effectType = "press"}
end
)"},
    };
    return list;
}

QString new_script(Batch& b, qlonglong object, const QString& name, const ScriptTemplate& from) {
    QString file = name.trimmed();
    if (file.endsWith(".lua", Qt::CaseInsensitive)) file.chop(4);
    static const QRegularExpression good("^[A-Za-z0-9_][A-Za-z0-9_ -]*$");
    if (!good.match(file).hasMatch()) throw DbError("The name can have letters from A to Z, digits, _ and -.");
    const QString path = "scripts/mods/" + file + ".lua", res = res_folder(b.db.path());
    if (res.isEmpty()) throw DbError("The client's res folder is not known: choose it in the Preview tab of any object.");
    if (!client_file(res, path).isEmpty()) throw DbError("There is already a script " + path.toStdString() + ". Choose another name.");
    QString text = QString::fromUtf8(from.text);
    b.put_file("res/" + path, text.replace("\n", "\r\n").toLatin1());
    if (object > 0) attach_script(b, object, path, from.server);
    return path;
}

} // namespace resource_manager
