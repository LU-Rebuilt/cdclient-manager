#include "columns.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>

namespace resource_manager {

const std::map<std::string, TableHelp>& column_help() {
    static const std::map<std::string, TableHelp> all = [] {
        std::map<std::string, TableHelp> out;
        QFile file(":/columns.json");
        if (!file.open(QIODevice::ReadOnly)) return out;
        const QJsonObject tables = QJsonDocument::fromJson(file.readAll()).object();
        for (auto t = tables.begin(); t != tables.end(); ++t) {
            if (!t->isObject()) continue;  // _about
            TableHelp& table = out[t.key().toStdString()];
            table.about = t->toObject()["about"].toString();
            const QJsonObject columns = t->toObject()["columns"].toObject();
            for (auto c = columns.begin(); c != columns.end(); ++c) {
                const QJsonObject o = c->toObject();
                ColumnHelp& h = table.columns[c.key().toStdString()];
                h = {o["about"].toString(), o["unit"].toString(), {}, o["refers"].toString(), o["used"].toString(), o["sure"].toString(), o["source"].toString()};
                const QJsonObject values = o["values"].toObject();
                for (auto v = values.begin(); v != values.end(); ++v) h.values.emplace_back(v.key(), v->toString());
                std::sort(h.values.begin(), h.values.end(), [](const auto& a, const auto& b) { return a.first.toInt() < b.first.toInt(); });
            }
        }
        return out;
    }();
    return all;
}

const TableHelp* help_of(const std::string& table) {
    const auto it = column_help().find(table);
    return it == column_help().end() ? nullptr : &it->second;
}

const ColumnHelp* help_of(const std::string& table, const std::string& column) {
    const TableHelp* t = help_of(table);
    if (!t) return nullptr;
    const auto it = t->columns.find(column);
    return it == t->columns.end() ? nullptr : &it->second;
}

QString about_text(const ColumnHelp& help) {
    return (help.sure == "guess" ? QString("Guess: ") : QString()) + help.about;
}

QString help_text(const std::string& table, const std::string& column) {
    const ColumnHelp* h = help_of(table, column);
    if (!h) return {};
    static const std::map<QString, QString> readers = {
        {"client", "Read by the game"}, {"server", "Read by the server only"}, {"both", "Read by the game and the server"}, {"nothing", "Nothing is known to read it"}};
    static const std::map<QString, QString> certainty = {{"guess", "Why it is a guess"}, {"server", "As DarkflameServer does it"}};
    QString out = "<b>" + QString::fromStdString(column).toHtmlEscaped() + "</b><br>" + about_text(*h).toHtmlEscaped();
    if (!h->unit.isEmpty()) out += "<br>Unit: " + h->unit.toHtmlEscaped();
    // Lists such as every kind of cooldown would fill the screen; the cell itself says what it is
    constexpr size_t kShown = 16;
    for (size_t i = 0; i < std::min(h->values.size(), kShown); ++i)
        out += "<br>" + h->values[i].first.toHtmlEscaped() + ": " + h->values[i].second.toHtmlEscaped();
    if (h->values.size() > kShown) out += QString("<br>… and %1 more").arg(h->values.size() - kShown);
    if (!h->refers.isEmpty()) out += "<br>Refers to " + h->refers.toHtmlEscaped();
    if (const auto it = readers.find(h->used); it != readers.end()) out += "<br><i>" + it->second + ".";
    else out += "<br><i>";
    if (const auto it = certainty.find(h->sure); it != certainty.end()) out += " " + it->second + ": " + h->source.toHtmlEscaped() + ".";
    return out + "</i>";
}

QString value_meaning(const std::string& table, const std::string& column, const QVariant& value) {
    const ColumnHelp* h = value.isValid() ? help_of(table, column) : nullptr;
    if (!h || h->values.empty()) return {};
    auto one = [&](const QString& number) {
        const auto it = std::find_if(h->values.begin(), h->values.end(), [&](const auto& v) { return v.first == number; });
        return it == h->values.end() ? QString() : it->second;
    };
    if (value.typeId() == QMetaType::Double) {  // a whole number in a column for others
        const double d = value.toDouble();
        return d == static_cast<double>(static_cast<qlonglong>(d)) ? one(QString::number(static_cast<qlonglong>(d))) : QString();
    }
    QStringList out;
    static const QRegularExpression between("[,;|]");
    for (const QString& part : value.toString().split(between, Qt::SkipEmptyParts))
        if (const QString text = one(part.trimmed()); !text.isEmpty()) out += text;
    return out.join("; ");
}

} // namespace resource_manager
