#include "mission_graph.h"

#include <algorithm>

namespace cdclient_manager {

namespace {

enum class Token { End, Open, Close, And, Or, Xor, Not, Word, Space };

Token token_at(const QString& text, qsizetype i) {
    if (i >= text.size()) return Token::End;
    switch (text[i].unicode()) {
    case 0: return Token::End;
    case ' ': case '\t': case '\r': case '\n': return Token::Space;
    case '!': case '~': return Token::Not;
    case '&': case ',': case ';': return Token::And;
    case '|': return Token::Or;
    case '^': return Token::Xor;
    case '(': return Token::Open;
    case ')': return Token::Close;
    default: return Token::Word;
    }
}

std::pair<qlonglong, int> operand(const QString& word) {
    auto number = [](const QString& s) {  // its leading digits
        qsizetype n = 0;
        while (n < s.size() && s[n].isDigit()) ++n;
        return s.left(n).toLongLong();
    };
    return {number(word.section(':', 0, 0)), word.contains(':') ? static_cast<int>(number(word.section(':', 1))) : 8};
}

// One level, up to its ')' or the end. Every operand is asked, so that the caller sees them all.
bool evaluate(const QString& text, qsizetype& i, const std::function<bool(qlonglong, int)>& is_met) {
    bool result = false, positive = true, seen = false;
    Token op = Token::Space;  // the first operand is the result
    auto apply = [&](bool value) {
        value = value == positive;
        if (!seen) result = value;
        else if (op == Token::Or) result = result || value;
        else if (op == Token::And) result = result && value;
        else if (op == Token::Xor) result = result != value;  // two without an operator between: the second is ignored
        seen = true;
        positive = true;
        op = Token::Space;
    };
    while (true) {
        const Token t = token_at(text, i);
        const qsizetype start = i++;
        switch (t) {
        case Token::End: --i; return result;
        case Token::Close: return result;
        case Token::Open: apply(evaluate(text, i, is_met)); break;
        case Token::Not: positive = !positive; break;
        case Token::And: case Token::Or: case Token::Xor: if (seen) op = t; break;
        case Token::Word: {
            while (token_at(text, i) == Token::Word) ++i;
            const auto [mission, state] = operand(text.mid(start, i - start));
            apply(is_met(mission, state));
            break;
        }
        case Token::Space: break;
        }
    }
}

} // namespace

bool prerequisites_met(const QString& expression, const std::function<bool(qlonglong, int)>& is_met) {
    qsizetype i = 0;
    return evaluate(expression, i, is_met);
}

std::vector<Prerequisite> prerequisites(const QString& expression) {
    std::vector<Prerequisite> out;
    prerequisites_met(expression, [&](qlonglong mission, int state) {
        if (mission > 0 && std::none_of(out.begin(), out.end(), [&](const Prerequisite& p) { return p.mission == mission && p.state == state; }))
            out.push_back({mission, state, false});
        return true;
    });
    // It is optional if the rest is enough without it.
    for (Prerequisite& p : out)
        p.optional = prerequisites_met(expression, [&](qlonglong mission, int state) { return mission != p.mission || state != p.state; });
    return out;
}

MissionGraph read_missions(DbManager& db, Names& names) {
    MissionGraph graph;
    const auto named = names.all("Missions", "id");
    db.query("SELECT id, isMission, offer_objectID, target_objectID, prereqMissionID FROM Missions;", [&](sqlite3_stmt* s) {
        MissionNode& m = graph.missions[sqlite3_column_int64(s, 0)];
        if (const auto n = named.find(sqlite3_column_int64(s, 0)); n != named.end()) m.name = n->second;
        m.is_mission = sqlite3_column_type(s, 1) == SQLITE_NULL || sqlite3_column_int(s, 1);
        m.giver = std::max<qlonglong>(sqlite3_column_int64(s, 2), 0);
        m.receiver = std::max<qlonglong>(sqlite3_column_int64(s, 3), 0);
        m.expression = db.text(s, 4).trimmed();
        m.needs = prerequisites(m.expression);
    });
    db.query("SELECT DISTINCT n.missionID, c.id FROM MissionNPCComponent n JOIN ComponentsRegistry c ON c.component_id=n.id AND c.component_type=73"
             " WHERE n.offersMission<>0;",
             [&](sqlite3_stmt* s) {
                 if (const auto m = graph.missions.find(sqlite3_column_int64(s, 0)); m != graph.missions.end())
                     m->second.offered_by.push_back(sqlite3_column_int64(s, 1));
             });
    for (const auto& [id, m] : graph.missions)
        for (const Prerequisite& p : m.needs)
            if (const auto other = graph.missions.find(p.mission); other != graph.missions.end())
                if (auto& by = other->second.needed_by; by.empty() || by.back() != id) by.push_back(id);

    // Start with those that need nothing, and go on until no more can be started.
    for (bool more = true; more;) {
        more = false;
        for (auto& [id, m] : graph.missions) {
            if (m.can_start) continue;
            const bool forbids = m.expression.contains('!') || m.expression.contains('~');  // not doing a mission is always possible
            m.can_start = m.expression.isEmpty() || forbids || prerequisites_met(m.expression, [&](qlonglong needed, int) {
                const auto other = graph.missions.find(needed);
                return other != graph.missions.end() && other->second.can_start;
            });
            more |= m.can_start;
        }
    }

    std::map<qlonglong, bool> objects;
    auto there = [&](qlonglong object) {
        const auto [known, added] = objects.try_emplace(object);
        if (added) known->second = db.first("SELECT 1 FROM Objects WHERE id=? LIMIT 1;", {object}).isValid();
        return known->second;
    };
    for (const auto& [id, m] : graph.missions) {
        QStringList gone, blocked;
        for (const Prerequisite& p : m.needs) {
            const auto other = graph.missions.find(p.mission);
            if (other == graph.missions.end()) gone << QString::number(p.mission);
            else if (!other->second.can_start) blocked << QString::number(p.mission);
        }
        if (!m.can_start) {
            // Does it wait for itself, over the others it needs?
            std::set<qlonglong> seen;
            std::vector<qlonglong> next{id};
            while (!next.empty()) {
                const auto at = graph.missions.find(next.back());
                next.pop_back();
                if (at == graph.missions.end() || at->second.can_start) continue;
                for (const Prerequisite& p : at->second.needs)
                    if (seen.insert(p.mission).second) next.push_back(p.mission);
            }
            QString why;
            if (seen.contains(id)) why = "it waits for itself, over " + blocked.join(", ");
            else if (!gone.isEmpty()) why = "it needs " + gone.join(", ") + ", which is not there";
            else why = "it needs " + blocked.join(", ") + ", which cannot be started";
            graph.problems.push_back({id, "Can never start: " + why});
        } else if (!gone.isEmpty()) {
            graph.problems.push_back({id, "Names a mission that is not there: " + gone.join(", ")});
        }
        if (m.is_mission && !m.giver && m.offered_by.empty()) graph.problems.push_back({id, "Nobody gives it"});
        if (m.giver && !there(m.giver)) graph.problems.push_back({id, QString("Its giver, object %1, is not there").arg(m.giver)});
        if (m.receiver && !there(m.receiver)) graph.problems.push_back({id, QString("Object %1, where it ends, is not there").arg(m.receiver)});
    }
    return graph;
}

} // namespace cdclient_manager
