#include "number_files.h"

#include "netdevil/common/ldf/ldf_reader.h"
#include "netdevil/zone/luz/luz_reader.h"
#include "netdevil/zone/luz/luz_writer.h"
#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/zone/lvl/lvl_writer.h"

#include <QRegularExpression>
#include <span>

namespace resource_manager {

namespace {

constexpr const char* kSkills = "SkillBehavior";

// skillID, iSkillID, IMPACT_SKILLID, CANNON_SKILL, PLAYER_SKILL2, AttackSkill, skillNum; not
// mobsKilled, skillTime or INDEX_SKILLZ
const char* table_of_name(const QString& name) {
    static const QRegularExpression skill("(?:skill|Skill|SKILL)s?S?_?(?:[iI][dD]|[nN]um|NUM)?\\d*$"), set("^[sS]kill_?[sS]et(?:_?[iI][dD])?$"), behavior("(?:behavior|Behavior|BEHAVIOR)_?[iI][dD]$");
    if (set.match(name).hasMatch()) return "ItemSetSkills";
    if (skill.match(name).hasMatch()) return kSkills;
    if (behavior.match(name).hasMatch()) return "BehaviorTemplate";
    return nullptr;
}

QByteArray in_script(const QString& name, const QByteArray& bytes, const Numbers& numbers, std::vector<NumberUse>& uses) {
    // A name; what may stand between it and its value; the value, or several in braces
    static const QRegularExpression given("([A-Za-z_]\\w*)(?:[\"']\\s*\\]?)?\\s*(?:==|~=|=|,|(?=\\{))\\s*(\\{[\\s\\d,]*\\d|\\d+)(?![\\w.])"), number("(?<![\\w.])\\d+(?![\\w.])");
    const QString text = QString::fromLatin1(bytes);  // a character for every byte
    struct Change { qsizetype at, length; QString to; };
    std::vector<Change> changes;
    auto line = [&](qsizetype at) { return static_cast<int>(text.left(at).count('\n')) + 1; };
    auto line_text = [&](qsizetype at) {
        const qsizetype from = text.lastIndexOf('\n', at) + 1, to = text.indexOf('\n', at);
        return text.mid(from, (to < 0 ? text.size() : to) - from).trimmed();
    };
    auto use = [&](qsizetype at, const std::string& table, qlonglong from, qlonglong to, bool changed) {
        uses.push_back({name, QString("line %1").arg(line(at)), table, from, to, changed, line_text(at)});
    };
    std::set<qsizetype> done;
    for (auto g = given.globalMatch(text); g.hasNext();) {
        const auto m = g.next();
        const char* table = table_of_name(m.captured(1));
        if (!table) continue;
        for (auto n = number.globalMatch(m.captured(2)); n.hasNext();) {
            const auto one = n.next();
            const qsizetype at = m.capturedStart(2) + one.capturedStart();
            const qlonglong from = one.captured().toLongLong();
            done.insert(at);
            if (const qlonglong* to = numbers.find(table, from)) {
                changes.push_back({at, one.capturedLength(), QString::number(*to)});
                use(at, table, from, *to, true);
            }
        }
    }
    for (auto n = number.globalMatch(text); n.hasNext();) {
        const auto one = n.next();
        if (done.contains(one.capturedStart())) continue;
        for (const auto& [table, all] : numbers.all())
            if (const auto to = all.find(one.captured().toLongLong()); to != all.end()) use(one.capturedStart(), table, to->first, to->second, false);
    }
    QString out = text;
    for (auto c = changes.rbegin(); c != changes.rend(); ++c) out.replace(c->at, c->length, c->to);
    return out.toLatin1();
}

QByteArray in_triggers(const QString& name, const QByteArray& bytes, const Numbers& numbers, std::vector<NumberUse>& uses) {
    static const QRegularExpression command("<command\\b[^>]*>"), cast("\\bid\\s*=\\s*[\"']castskill[\"']", QRegularExpression::CaseInsensitiveOption), args("\\bargs\\s*=\\s*[\"']\\s*(\\d+)");
    QString text = QString::fromLatin1(bytes);
    for (qsizetype from = 0;;) {
        const auto m = command.match(text, from);
        if (!m.hasMatch()) break;
        from = m.capturedEnd();
        const auto number = args.match(m.captured());
        if (!cast.match(m.captured()).hasMatch() || !number.hasMatch()) continue;
        const qlonglong old = number.captured(1).toLongLong();
        const qlonglong* to = numbers.find(kSkills, old);
        if (!to) continue;
        uses.push_back({name, QString("line %1").arg(text.left(m.capturedStart()).count('\n') + 1), kSkills, old, *to, true, m.captured()});
        text.replace(m.capturedStart() + number.capturedStart(1), number.capturedLength(1), QString::number(*to));
        from += QString::number(*to).size() - number.capturedLength(1);
    }
    return text.toLatin1();
}

std::span<const uint8_t> span_of(const QByteArray& b) { return {reinterpret_cast<const uint8_t*>(b.constData()), static_cast<size_t>(b.size())}; }
QByteArray bytes_of(const std::vector<uint8_t>& v) { return QByteArray(reinterpret_cast<const char*>(v.data()), static_cast<qsizetype>(v.size())); }

struct InZone {
    const QString& name;
    const Numbers& numbers;
    std::vector<NumberUse>& uses;
    bool changed = false;

    void add(const QString& where, const std::string& table, qlonglong from, qlonglong to, const QString& text) {
        uses.push_back({name, where, table, from, to, true, text});
        changed = true;
    }
    template <typename T> void lot(const QString& where, T& value) {
        const qlonglong from = static_cast<qlonglong>(value);
        const qlonglong* to = numbers.find("Objects", from);
        if (!to) return;
        value = static_cast<T>(*to);
        add(where, "Objects", from, *to, "places it");
    }
    void settings(const QString& where, std::vector<lu::assets::LdfEntry>& all) {
        for (auto& e : all) {
            const QString key = QString::fromStdString(e.key);
            const char* table = key.compare("spawntemplate", Qt::CaseInsensitive) == 0 ? "Objects" : table_of_name(key);
            bool number = false;
            const qlonglong from = QString::fromStdString(e.raw_value).trimmed().toLongLong(&number);
            const qlonglong* to = table && number ? numbers.find(table, from) : nullptr;
            if (!to) continue;
            e.raw_value = std::to_string(*to);
            e.value = lu::assets::ldf_parse_value(e.type, e.raw_value);
            add(where, table, from, *to, key);
        }
    }
    void leave(const QString& why) { uses.push_back({name, {}, {}, 0, 0, false, why}); }
};

QByteArray in_scene(const QString& name, const QByteArray& bytes, const Numbers& numbers, std::vector<NumberUse>& uses) {
    // Most scenes have none, and some are large
    auto utf16 = [](const char* s) { const QString t(s); return QByteArray(reinterpret_cast<const char*>(t.utf16()), t.size() * 2); };
    static const QByteArray lower = utf16("kill"), upper = utf16("KILL");
    if (!numbers.all().contains("Objects") && !bytes.contains(lower) && !bytes.contains(upper)) return bytes;
    InZone in{name, numbers, uses};
    try {
        auto lvl = lu::assets::lvl_parse(span_of(bytes));
        const bool same = bytes_of(lu::assets::lvl_write(lvl)) == bytes;
        const size_t before = uses.size();
        for (auto& o : lvl.objects) {
            const QString where = QString("object %1").arg(o.object_id);
            in.lot(where, o.lot);
            in.settings(where, o.config);
        }
        if (!in.changed) return bytes;
        if (same) return bytes_of(lu::assets::lvl_write(lvl));
        for (size_t i = before; i < uses.size(); ++i) uses[i].changed = false;
    } catch (const std::exception& e) {
        in.leave("cannot be read: " + QString::fromUtf8(e.what()));
    }
    return bytes;
}

QByteArray in_zone(const QString& name, const QByteArray& bytes, const Numbers& numbers, std::vector<NumberUse>& uses) {
    static const QRegularExpression value("^(\\d+:)?(\\d+)$");
    InZone in{name, numbers, uses};
    try {
        auto luz = lu::assets::luz_parse(span_of(bytes));
        const bool same = bytes_of(lu::assets::luz_write(luz)) == bytes;
        const size_t before = uses.size();
        for (auto& path : luz.paths) {
            const QString where = "path " + QString::fromStdString(path.name);
            if (path.path_type == lu::assets::LuzPathType::Spawner) in.lot(where, path.spawner.spawned_lot);
            for (auto& w : path.waypoints)
                for (auto& [key, text] : w.config) {
                    if (QString::fromStdString(key).compare("castskill", Qt::CaseInsensitive) != 0) continue;
                    const auto m = value.match(QString::fromStdString(text));
                    const qlonglong from = m.captured(2).toLongLong();
                    const qlonglong* to = m.hasMatch() ? numbers.find(kSkills, from) : nullptr;
                    if (!to) continue;
                    text = m.captured(1).toStdString() + std::to_string(*to);
                    in.add(where, kSkills, from, *to, "castskill");
                }
        }
        if (!in.changed) return bytes;
        if (same) return bytes_of(lu::assets::luz_write(luz));
        for (size_t i = before; i < uses.size(); ++i) uses[i].changed = false;
    } catch (const std::exception& e) {
        in.leave("cannot be read: " + QString::fromUtf8(e.what()));
    }
    return bytes;
}

// The text keys "NDSID: {1250,node}" of an animation cast a skill. No animation of the game has one.
void in_animation(const QString& name, const QByteArray& bytes, const Numbers& numbers, std::vector<NumberUse>& uses) {
    static const QRegularExpression key("NDSID:\\s*\\{?\\s*(\\d+)");
    const QString text = QString::fromLatin1(bytes);
    for (auto g = key.globalMatch(text); g.hasNext();) {
        const auto m = g.next();
        const qlonglong from = m.captured(1).toLongLong();
        if (const qlonglong* to = numbers.find(kSkills, from)) uses.push_back({name, "text key", kSkills, from, *to, false, m.captured()});
    }
}

} // namespace

bool has_numbers(const QString& name) {
    for (const char* end : {".lua", ".lutriggers", ".lvl", ".luz", ".kf"})
        if (name.endsWith(QLatin1String(end), Qt::CaseInsensitive)) return true;
    return false;
}

QByteArray with_numbers(const QString& name, const QByteArray& bytes, const Numbers& numbers, std::vector<NumberUse>& uses) {
    if (numbers.empty()) return bytes;
    auto is = [&](const char* end) { return name.endsWith(QLatin1String(end), Qt::CaseInsensitive); };
    if (is(".lua")) return in_script(name, bytes, numbers, uses);
    if (is(".lutriggers")) return in_triggers(name, bytes, numbers, uses);
    if (is(".lvl")) return in_scene(name, bytes, numbers, uses);
    if (is(".luz")) return in_zone(name, bytes, numbers, uses);
    if (is(".kf")) in_animation(name, bytes, numbers, uses);
    return bytes;
}

} // namespace resource_manager
