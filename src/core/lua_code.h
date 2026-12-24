#pragma once
// lua_code.h — reads Lua 5.1 without running it: whether it is correct, and what it names.
//
// The client has Lua 5.1 with its default settings: `module`, `#`, no `goto`, and its own message
// "nesting of [[...]] is deprecated". Checked against luac 5.1 on every script of 1.10.64.

#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

namespace resource_manager {

struct LuaToken {
    enum class Kind { Name, Keyword, Number, String, Comment, Symbol, End } kind = Kind::End;
    qsizetype at = 0, length = 0;
    int line = 1;        // where it ends, as Lua counts
    int first_line = 1;
    QString error;       // not empty: nothing after it can be read
    int open = -1;       // a comment or [[text]] that does not end: how many = its brackets have
};
// One after the other, comments included, spaces not.
class LuaLexer {
public:
    explicit LuaLexer(QStringView text) : text_(text) {}
    LuaToken next();
    // For a text that starts inside a comment or [[text]] with this many =. False: it does not end here.
    bool skip_long(int level);
    qsizetype at() const { return at_; }

private:
    bool long_bracket(int level, QString* error);
    QStringView text_;
    qsizetype at_ = 0;
    int line_ = 1;
};

struct LuaCode {
    struct Problem { int line; QString text; };
    std::optional<Problem> error;  // the first one. What comes after it was not read
    // Line numbers start at 1
    struct Function { QString name; QStringList parameters; int line = 0, last = 0; bool global = false; };
    std::vector<Function> functions;  // with a name
    struct Call {                     // owner:name{...}
        QString owner;                // the name before the colon; "GetTimer()" after a call; or empty
        QString name;
        int line = 0;
        QStringList arguments;        // the names in {...}
        QStringList results;          // owner:name{}.result
    };
    std::vector<Call> calls;
    struct Field { QString handler, name; int line = 0; };  // msg.name, msg being the last parameter of a global function
    std::vector<Field> fields;
    struct Global { QString name; int line = 0; int function = -1; bool set = false; };  // function: which of the outermost ones; -1: outside
    std::vector<Global> globals;
    struct Require { QString name; int line = 0; };
    std::vector<Require> requires_;
};
// text: lines end with \n alone, as ScriptText makes them
LuaCode read_lua(const QString& text);
bool is_lua_keyword(QStringView word);

} // namespace resource_manager
