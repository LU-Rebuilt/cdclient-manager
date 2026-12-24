#include "lua_code.h"

#include <QSet>
#include <algorithm>
#include <array>

namespace resource_manager {

namespace {

// Lua 5.1 knows only the letters of ASCII
bool letter(QChar c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool digit(QChar c) { return c >= '0' && c <= '9'; }
bool hex(QChar c) { return digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

// What strtod() takes, and whole numbers in hex
bool is_number(QStringView s) {
    qsizetype i = 0;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return std::all_of(s.begin() + 2, s.end(), hex);
    qsizetype digits = 0;
    while (i < s.size() && digit(s[i])) ++i, ++digits;
    if (i < s.size() && s[i] == '.') ++i;
    while (i < s.size() && digit(s[i])) ++i, ++digits;
    if (!digits) return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        const qsizetype from = i;
        while (i < s.size() && digit(s[i])) ++i;
        if (i == from) return false;
    }
    return i == s.size();
}

struct Stop {};  // thrown at the first error

} // namespace

bool is_lua_keyword(QStringView word) {
    static constexpr std::array words = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    return std::any_of(words.begin(), words.end(), [&](const char* w) { return word == QLatin1StringView(w); });
}

bool LuaLexer::long_bracket(int level, QString* error) {
    while (at_ < text_.size()) {
        const QChar c = text_[at_++];
        if (c == '\n') ++line_;
        if (c != ']' && c != '[') continue;
        qsizetype i = at_;
        while (i < text_.size() && text_[i] == '=') ++i;
        if (i - at_ != level || i >= text_.size() || text_[i] != c) continue;
        at_ = i + 1;
        if (c == ']') return true;
        if (level == 0 && error) {
            *error = "[[ inside [[ ]] is not allowed. Use [=[ ]=] around it";
            return true;
        }
    }
    return false;
}

bool LuaLexer::skip_long(int level) { return long_bracket(level, nullptr); }

LuaToken LuaLexer::next() {
    auto peek = [&](qsizetype n = 0) { return at_ + n < text_.size() ? text_[at_ + n] : QChar(); };
    while (at_ < text_.size() && (text_[at_] == ' ' || (text_[at_] >= '\t' && text_[at_] <= '\r')))
        if (text_[at_++] == '\n') ++line_;
    LuaToken t;
    t.at = at_;
    t.first_line = line_;
    auto done = [&](LuaToken::Kind kind) {
        t.kind = kind;
        t.length = at_ - t.at;
        t.line = line_;
        return t;
    };
    if (at_ >= text_.size()) return done(LuaToken::Kind::End);
    const QChar c = text_[at_];

    // How many = are in [==[, or -1
    auto level_at = [&](qsizetype i) {
        if (i >= text_.size() || text_[i] != '[') return -1;
        int level = 0;
        while (++i < text_.size() && text_[i] == '=') ++level;
        return i < text_.size() && text_[i] == '[' ? level : -1;
    };
    auto long_text = [&](int level, const char* what) {
        at_ += level + 2;
        if (!long_bracket(level, &t.error)) {
            t.error = QString("this %1 does not end").arg(what);
            t.open = level;
        }
    };
    if (c == '-' && peek(1) == '-') {
        at_ += 2;
        if (const int level = level_at(at_); level >= 0) long_text(level, "comment");
        else while (at_ < text_.size() && text_[at_] != '\n') ++at_;
        return done(LuaToken::Kind::Comment);
    }
    if (letter(c)) {
        while (letter(peek()) || digit(peek())) ++at_;
        return done(is_lua_keyword(text_.sliced(t.at, at_ - t.at)) ? LuaToken::Kind::Keyword : LuaToken::Kind::Name);
    }
    if (digit(c) || (c == '.' && digit(peek(1)))) {
        while (digit(peek()) || peek() == '.') ++at_;
        if ((peek() == 'e' || peek() == 'E')) {
            ++at_;
            if (peek() == '+' || peek() == '-') ++at_;
        }
        while (letter(peek()) || digit(peek())) ++at_;
        if (const auto number = text_.sliced(t.at, at_ - t.at); !is_number(number)) t.error = QString("%1 is not a number").arg(number);
        return done(LuaToken::Kind::Number);
    }
    if (c == '"' || c == '\'') {
        ++at_;
        while (true) {
            if (at_ >= text_.size() || text_[at_] == '\n') {
                t.error = "this text does not end. The closing quote is missing";
                break;
            }
            const QChar here = text_[at_++];
            if (here == c) break;
            if (here != '\\' || at_ >= text_.size()) continue;
            if (text_[at_] == '\n') {
                ++line_;
                ++at_;
            } else if (digit(text_[at_])) {
                int value = 0;
                for (int i = 0; i < 3 && digit(peek()); ++i) value = value * 10 + text_[at_++].digitValue();
                if (value > 255) {
                    t.error = QString("\\%1 is not a letter: the highest is \\255").arg(value);
                    break;
                }
            } else {
                ++at_;
            }
        }
        return done(LuaToken::Kind::String);
    }
    if (c == '[') {
        if (const int level = level_at(at_); level >= 0) {
            long_text(level, "text");
            return done(LuaToken::Kind::String);
        }
        if (peek(1) == '=') t.error = "a second [ is missing";
    }
    if (c == '.') at_ += peek(1) == '.' ? peek(2) == '.' ? 3 : 2 : 1;
    else if ((c == '=' || c == '~' || c == '<' || c == '>') && peek(1) == '=') at_ += 2;
    else ++at_;
    return done(LuaToken::Kind::Symbol);
}

namespace {

class Parser {
public:
    explicit Parser(const QString& text) : text_(text), lexer_(text_) {}

    LuaCode read() {
        functions_.push_back({{}, {}, 0, true});
        try {
            step();
            step();
            block();
            if (now_.kind != LuaToken::Kind::End) {
                if (is("end")) fail(now_.line, "there is one 'end' too many here, or something is missing before it");
                unexpected("a new statement expected");
            }
        } catch (const Stop&) {}
        return std::move(out_);
    }

private:
    using Kind = LuaToken::Kind;
    struct Function { QString name; QString message; qsizetype locals; bool any_arguments; };
    struct Nested {  // Lua itself stops at 200
        explicit Nested(Parser& p) : p(p) { if (++p.depth_ > 200) p.fail(p.now_.line, "too many things inside each other"); }
        ~Nested() { --p.depth_; }
        Parser& p;
    };
    enum class What { Other, Variable, Call };

    [[noreturn]] void fail(int line, const QString& text) {
        out_.error = {line, text};
        throw Stop{};
    }
    QString shown(const LuaToken& t) const {
        if (t.kind == Kind::End) return "the end of the file";
        const QString s = text_.mid(t.at, std::min<qsizetype>(t.length, 40)).section('\n', 0, 0);
        return s.startsWith('\'') || s.startsWith('"') ? s : "'" + s + "'";
    }
    [[noreturn]] void unexpected(const QString& expected) { fail(now_.line, QString("%1, but here is %2").arg(expected, shown(now_))); }

    void step() {
        last_line_ = now_.line;
        now_ = after_;
        // An error counts when it is its turn, or an earlier one would be hidden
        if (!now_.error.isEmpty()) fail(now_.line, now_.error);
        if (after_.error.isEmpty())
            do after_ = lexer_.next(); while (after_.kind == Kind::Comment && after_.error.isEmpty());
    }
    QStringView word(const LuaToken& t) const { return QStringView(text_).mid(t.at, t.length); }
    bool is(const LuaToken& t, const char* what) const { return (t.kind == Kind::Keyword || t.kind == Kind::Symbol) && word(t) == QLatin1StringView(what); }
    bool is(const char* what) const { return is(now_, what); }
    bool take(const char* what) {
        if (!is(what)) return false;
        step();
        return true;
    }
    void expect(const char* what) { if (!take(what)) unexpected(QString("'%1' expected").arg(what)); }
    void close(const char* what, const char* opened, int line) {
        if (take(what)) return;
        if (line == now_.line) unexpected(QString("'%1' expected").arg(what));
        unexpected(QString("'%1' expected for the '%2' of line %3").arg(what, opened).arg(line));
    }
    QString name() {
        if (now_.kind != Kind::Name) unexpected("a name expected");
        const QString n = word(now_).toString();
        step();
        return n;
    }

    // --- Scopes ---
    struct Scope {
        explicit Scope(Parser& p) : p(p), locals(p.locals_.size()) {}
        ~Scope() { p.locals_.resize(locals); }
        Parser& p;
        qsizetype locals;
    };
    bool is_local(const QString& n) const { return locals_.contains(n); }
    void use(const QString& n, int line, bool set) { if (!is_local(n)) out_.globals.push_back({n, line, functions_.size() > 1 ? outermost_ : -1, set}); }

    // --- Statements ---
    bool block_ends() const { return now_.kind == Kind::End || is("end") || is("else") || is("elseif") || is("until"); }
    void block() {
        const Nested nested(*this);
        while (!block_ends()) {
            const bool last = is("return") || is("break");
            statement();
            take(";");
            if (last) {
                if (!block_ends()) unexpected("nothing may follow a 'return' or 'break' in the same block: 'end' expected");
                return;
            }
        }
    }
    void scoped_block() {
        const Scope scope(*this);
        block();
    }
    void loop(const char* close_with, const char* opened, int line) {
        ++loops_;
        scoped_block();
        --loops_;
        close(close_with, opened, line);
    }
    void statement() {
        const Nested nested(*this);
        const int line = now_.line;
        if (take("if")) {
            expression();
            expect("then");
            scoped_block();
            while (true) {
                if (take("elseif")) {
                    expression();
                    expect("then");
                    scoped_block();
                    continue;
                }
                if (take("else")) scoped_block();
                break;
            }
            close("end", "if", line);
        } else if (take("while")) {
            expression();
            expect("do");
            loop("end", "while", line);
        } else if (take("do")) {
            scoped_block();
            close("end", "do", line);
        } else if (take("for")) {
            for_loop(line);
        } else if (take("repeat")) {
            const Scope scope(*this);  // the condition sees the locals of the block
            ++loops_;
            block();
            --loops_;
            close("until", "repeat", line);
            expression();
        } else if (take("function")) {
            QString n = name();
            const bool plain = !is(".") && !is(":");
            use(n, line, plain);
            while (take(".")) n += "." + name();
            const bool method = take(":");
            if (method) n += ":" + name();
            body(n, line, method, plain && !is_local(n));
        } else if (take("local")) {
            if (take("function")) {
                const QString n = name();
                locals_ << n;
                body(n, line, false, false);
                return;
            }
            QStringList names{name()};
            while (take(",")) names << name();
            if (take("=")) expressions();
            locals_ += names;
        } else if (take("return")) {
            if (!block_ends() && !is(";")) expressions();
        } else if (is("break")) {
            if (!loops_) fail(line, "'break' without a loop around it");
            step();
        } else {
            assignment_or_call();
        }
    }
    void for_loop(int line) {
        const Scope scope(*this);
        QStringList names{name()};
        if (take("=")) {
            expression();
            expect(",");
            expression();
            if (take(",")) expression();
        } else {
            while (take(",")) names << name();
            if (!is("in")) unexpected(names.size() == 1 ? "'=' or 'in' expected" : "'in' expected");
            step();
            expressions();
        }
        expect("do");
        locals_ += names;
        loop("end", "for", line);
    }
    void assignment_or_call() {
        struct Target { QString name; int line; };
        std::vector<Target> targets;
        const size_t from = out_.globals.size();
        const int line = now_.line;
        const bool alone = now_.kind == Kind::Name && (is(after_, "=") || is(after_, ","));
        const QString n = alone ? word(now_).toString() : QString();
        const What what = suffixed();
        if (what == What::Call && !is("=") && !is(",")) return;
        if (what != What::Variable) {
            if (is("=") || is(",")) fail(line, "only a variable can be given a value");
            unexpected("'=' or a call expected");
        }
        if (!is("=") && !is(",")) unexpected("'=' expected");
        if (alone) targets.push_back({n, line});
        while (take(",")) {
            const Nested nested(*this);
            const bool simple = now_.kind == Kind::Name && (is(after_, "=") || is(after_, ","));
            if (simple) targets.push_back({word(now_).toString(), now_.line});
            if (suffixed() != What::Variable) unexpected("a variable expected");
        }
        const size_t to = out_.globals.size();
        expect("=");
        expressions();
        for (size_t i = from; i < to; ++i)
            for (const Target& t : targets)
                if (out_.globals[i].name == t.name && out_.globals[i].line == t.line) out_.globals[i].set = true;
    }

    // --- Expressions ---
    void expressions() {
        expression();
        while (take(",")) expression();
    }
    void expression(int limit = 0) {
        const Nested nested(*this);
        if (is("not") || is("-") || is("#")) {
            step();
            expression(8);
        } else {
            simple();
        }
        struct Operator { const char* text; int left, right; };
        static constexpr Operator operators[] = {{"+", 6, 6}, {"-", 6, 6}, {"*", 7, 7}, {"/", 7, 7}, {"%", 7, 7}, {"^", 10, 9}, {"..", 5, 4}, {"~=", 3, 3}, {"==", 3, 3},
                                                 {"<", 3, 3}, {"<=", 3, 3}, {">", 3, 3}, {">=", 3, 3}, {"and", 2, 2}, {"or", 1, 1}};
        while (true) {
            const auto* o = std::find_if(std::begin(operators), std::end(operators), [&](const Operator& each) { return is(each.text); });
            if (o == std::end(operators) || o->left <= limit) return;
            step();
            expression(o->right);
        }
    }
    void simple() {
        if (now_.kind == Kind::Number || now_.kind == Kind::String || is("nil") || is("true") || is("false")) return step();
        if (is("...")) {
            if (!functions_.back().any_arguments) fail(now_.line, "'...' outside a function that has it as a parameter");
            return step();
        }
        if (is("{")) {
            table();
            return;
        }
        if (is("function")) {
            const int line = now_.line;
            step();
            body({}, line, false, false);
            return;
        }
        suffixed();
    }
    QStringList table() {
        const Nested nested(*this);
        const int line = now_.line;
        QStringList keys;
        expect("{");
        while (!is("}")) {
            if (now_.kind == Kind::Name && is(after_, "=")) {
                keys << name();
                step();
            } else if (take("[")) {
                expression();
                expect("]");
                expect("=");
            }
            expression();
            if (!take(",") && !take(";")) break;
        }
        close("}", "{", line);
        return keys;
    }
    // (...), {...} or "..."; the names in {...}, and a text alone
    QStringList arguments(QString* only_text = nullptr) {
        if (now_.kind == Kind::String) {
            if (only_text) *only_text = string_value(now_);
            step();
            return {};
        }
        if (is("{")) return table();
        const int line = now_.line;
        if (is("(") && line != last_line_) fail(line, "Lua cannot tell whether this ( belongs to the line before. Put a ; there, or the ( on the same line");
        if (!take("(")) unexpected("the arguments of a call expected: '('");
        QStringList keys;
        if (!is(")")) {
            if (only_text && now_.kind == Kind::String && is(after_, ")")) *only_text = string_value(now_);
            if (is("{")) keys = only_table();
            else expression();
            while (take(",")) expression();
        }
        close(")", "(", line);
        return keys;
    }
    QStringList only_table() {
        const QStringList keys = table();
        // ({...}) is the usual thing; what else may follow a table is an operator
        if (!is(")") && !is(",")) unexpected("')' expected");
        return keys;
    }
    QString string_value(const LuaToken& t) const {
        QStringView s = word(t);
        if (s.startsWith('[')) {
            const qsizetype edge = s.indexOf('[', 1) + 1;
            return s.sliced(edge, std::max<qsizetype>(s.size() - 2 * edge, 0)).toString();
        }
        return s.sliced(1, std::max<qsizetype>(s.size() - 2, 0)).toString().replace("\\\\", "\\");
    }
    What suffixed() {
        QString base;  // the name so far
        What what = What::Variable;
        const int first = now_.line;
        if (now_.kind == Kind::Name) {
            base = word(now_).toString();
            use(base, first, false);
            step();
        } else if (take("(")) {
            expression();
            close(")", "(", first);
            what = What::Other;
        } else {
            unexpected("a value or a name expected");
        }
        qsizetype call = -1;  // the method call right before this, for its results
        const QString started = base;
        bool plain = true;
        while (true) {
            if (is(".")) {
                step();
                const int line = now_.line;
                const QString field = name();
                if (call >= 0) out_.calls[static_cast<size_t>(call)].results << field;
                // The message is the last parameter of the function around
                for (auto f = functions_.rbegin(); plain && f != functions_.rend(); ++f)
                    if (!f->message.isEmpty() && f->message == started) {
                        out_.fields.push_back({f->name, field, line});
                        break;
                    }
                base = field;
                plain = false;
                call = -1;
                what = What::Variable;
            } else if (is("[")) {
                step();
                expression();
                expect("]");
                base.clear();
                plain = false;
                call = -1;
                what = What::Variable;
            } else if (is(":")) {
                step();
                const int line = now_.line;
                const QString n = name();
                out_.calls.push_back({base, n, line, {}, {}});
                call = static_cast<qsizetype>(out_.calls.size()) - 1;
                const auto keys = arguments();
                out_.calls[static_cast<size_t>(call)].arguments = keys;
                base = n + "()";
                plain = false;
                what = What::Call;
            } else if (is("(") || is("{") || now_.kind == Kind::String) {
                QString text;
                const int line = now_.line;
                arguments(&text);
                if (plain && started == "require" && !text.isEmpty()) out_.requires_.push_back({text, line});
                base += "()";
                plain = false;
                call = -1;
                what = What::Call;
            } else {
                return what;
            }
        }
    }
    void body(const QString& n, int line, bool method, bool global) {
        const Nested nested(*this);
        const Scope scope(*this);
        Function f{global ? n : QString(), {}, 0, false};
        if (method) locals_ << "self";
        QStringList parameters;
        expect("(");
        if (!is(")"))
            do {
                if (take("...")) {
                    f.any_arguments = true;
                    parameters << "...";
                    break;
                }
                if (now_.kind != Kind::Name) unexpected("a parameter expected");
                parameters << name();
            } while (take(","));
        expect(")");
        locals_ += parameters;
        if (global && parameters.size() > 1) f.message = parameters.last();
        if (f.any_arguments) locals_ << "arg";
        if (functions_.size() == 1) ++outermost_;
        functions_.push_back(f);
        const int loops = std::exchange(loops_, 0);
        const size_t at = out_.functions.size();
        if (!n.isEmpty()) out_.functions.push_back({n, parameters, line, line, global});
        block();
        loops_ = loops;
        functions_.pop_back();
        const int last = now_.line;
        close("end", "function", line);
        if (!n.isEmpty()) out_.functions[at].last = last;
    }

    const QString text_;
    LuaLexer lexer_;
    LuaToken now_, after_;
    int last_line_ = 1, depth_ = 0, loops_ = 0, outermost_ = -1;
    QStringList locals_;
    std::vector<Function> functions_;
    LuaCode out_;
};

} // namespace

LuaCode read_lua(const QString& text) {
    // The first line may be one for a Unix shell
    if (!text.startsWith('#')) return Parser(text).read();
    const qsizetype end = text.indexOf('\n');
    return Parser(QString(end < 0 ? text.size() : end, ' ') + (end < 0 ? QString() : text.mid(end))).read();
}

} // namespace resource_manager
