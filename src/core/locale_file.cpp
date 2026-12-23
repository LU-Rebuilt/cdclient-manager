#include "locale_file.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QXmlStreamReader>
#include <algorithm>

namespace cdclient_manager {

const std::vector<PhraseKind>& phrase_kinds() {
    static const std::vector<PhraseKind> list = {
        {"Objects", "name", "Name", false},
        {"Objects", "description", "Description", true},
        {"Missions", "name", "Name", false},
        {"MissionText", "description", "Description", true},
        {"MissionText", "offer", "Offer", true},
        {"MissionText", "offer_repeatable", "Offer, when repeated", true},
        {"MissionText", "accept_chat_bubble", "Said when accepted", true},
        {"MissionText", "in_progress", "While in progress", true},
        {"MissionText", "ready_to_complete", "Ready to complete", true},
        {"MissionText", "completion_succeed_tip", "Tip when done", true},
        {"MissionText", "chat_state_1", "Chat, state 1", true},
        {"MissionText", "chat_state_2", "Chat, state 2", true},
        {"MissionText", "chat_state_3", "Chat, state 3", true},
        {"MissionText", "chat_state_4", "Chat, state 4", true},
        {"MissionText", "chat_state_3_turnin", "Chat, state 3, turn-in", true},
        {"MissionText", "chat_state_4_turnin", "Chat, state 4, turn-in", true},
        {"MissionTasks", "description", "Description", false},
        {"MissionEmail", "senderName", "Sender", false},
        {"MissionEmail", "subjectText", "Subject", false},
        {"MissionEmail", "bodyText", "Body", true},
        {"MissionEmail", "announceText", "Announcement", true},
        {"SkillBehavior", "name", "Name", false},
        {"SkillBehavior", "descriptionUI", "Description", true},
        {"ItemSets", "kitName", "Name", false},
        {"Activities", "ActivityName", "Name", false},
        {"Preconditions", "FailureReason", "Shown when not met", true},
        {"ZoneTable", "DisplayDescription", "Name", false},
        {"ZoneTable", "summary", "Summary", true},
        {"PropertyTemplate", "name", "Name", false},
        {"PropertyTemplate", "description", "Description", true},
    };
    return list;
}

QString phrase_id(const PhraseKind& kind, qlonglong key) {
    return QString("%1_%2_%3").arg(kind.table).arg(key).arg(kind.suffix);
}

static QByteArray escaped(const QString& text) {
    QString out;
    for (QChar c : text) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\'') out += "&apos;";
        else if (c == '\n') out += "&#x0A;";  // as the original file has them
        else if (c.unicode() >= 0x20) out += c;
    }
    return out.toUtf8();
}

void LocaleFile::load(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw DbError("Could not open " + path.toStdString());
    LocaleFile read;
    read.path_ = path;
    read.content_ = file.readAll();
    read.index();
    if (read.languages_.isEmpty()) throw DbError(path.toStdString() + " lists no languages; is it a locale.xml?");
    *this = std::move(read);
}

void LocaleFile::restore(const QByteArray& content) {
    content_ = content;
    index();
}

void LocaleFile::index() {
    languages_.clear();
    texts_.clear();
    QString id;
    bool phrases = false;
    QXmlStreamReader xml(content_);
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::EndElement && xml.name() == QLatin1String("phrases")) phrases = false;
        if (token != QXmlStreamReader::StartElement) continue;
        if (xml.name() == QLatin1String("phrases")) phrases = true;
        else if (xml.name() == QLatin1String("locale")) languages_ << xml.readElementText();
        else if (xml.name() == QLatin1String("phrase")) id = xml.attributes().value("id").toString();
        else if (phrases && xml.name() == QLatin1String("translation")) {
            const QString language = xml.attributes().value("locale").toString();
            const QString text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
            texts_[id][language] = text.isNull() ? QString("") : text;
        }
    }
    if (xml.hasError()) throw DbError("locale.xml: " + xml.errorString().toStdString());
}

QString LocaleFile::text(const QString& id, const QString& language) const {
    const auto it = texts_.constFind(id);
    return it == texts_.constEnd() ? QString() : it->value(language.isEmpty() ? languages_.value(0) : language);
}

void LocaleFile::set(const QString& id, const QString& language, const QString& text) {
    if (!is_loaded()) throw DbError("No locale.xml is loaded.");
    if (text == this->text(id, language) && text.isNull() == this->text(id, language).isNull()) return;
    const QByteArray open = "<phrase id=\"" + escaped(id) + "\">", close = "</phrase>";
    const QByteArray tag = "<translation locale=\"" + escaped(language) + "\">", end = "</translation>";
    const QByteArray line = "            " + tag + escaped(text) + end + "\n";
    const QByteArray newline = content_.contains("\r\n") ? "\r\n" : "\n";
    auto with_newline = [&](QByteArray b) { return newline == "\n" ? b : b.replace("\n", newline); };
    // How many phrases there are
    auto count = [&](int change) {
        const qsizetype at = content_.indexOf("<phrases count=\"");
        if (at < 0) return;
        const qsizetype from = at + 16, to = content_.indexOf('"', from);
        content_.replace(from, to - from, QByteArray::number(content_.mid(from, to - from).toInt() + change));
    };

    const qsizetype start = content_.indexOf(open);
    if (start < 0) {
        if (text.isNull()) return;
        const qsizetype list_end = content_.indexOf("</phrases>");
        if (list_end < 0) throw DbError("locale.xml has no list of phrases.");
        const qsizetype at = content_.lastIndexOf('\n', list_end) + 1;
        content_.insert(at, with_newline("        " + open + "\n" + line + "        " + close + "\n"));
        count(1);
    } else {
        const qsizetype stop = content_.indexOf(close, start);
        if (stop < 0) throw DbError("locale.xml: phrase " + id.toStdString() + " does not end.");
        const qsizetype at = content_.indexOf(tag, start);
        const bool there = at >= 0 && at < stop;
        if (there && !text.isNull()) {
            const qsizetype from = at + tag.size();
            content_.replace(from, content_.indexOf(end, from) - from, escaped(text));
        } else if (there) {
            const qsizetype from = content_.lastIndexOf('\n', at) + 1;
            content_.remove(from, content_.indexOf('\n', content_.indexOf(end, at)) + 1 - from);
            if (texts_.value(id).size() == 1) {  // it was the last one
                const qsizetype first = content_.lastIndexOf('\n', start) + 1;
                content_.remove(first, content_.indexOf('\n', content_.indexOf(close, first)) + 1 - first);
                count(-1);
            }
        } else {
            // In the order of the list of languages
            qsizetype before = content_.lastIndexOf('\n', stop) + 1;
            for (qsizetype i = languages_.indexOf(language) + 1; i > 0 && i < languages_.size(); ++i) {
                const qsizetype next = content_.indexOf("<translation locale=\"" + escaped(languages_[i]) + "\">", start);
                if (next < 0 || next >= stop) continue;
                before = content_.lastIndexOf('\n', next) + 1;
                break;
            }
            content_.insert(before, with_newline(line));
        }
    }
    if (!text.isNull()) {
        texts_[id][language] = text;
    } else {
        texts_[id].remove(language);
        if (texts_[id].isEmpty()) texts_.remove(id);
    }
}

void LocaleFile::save() {
    const QFileInfo info(path_);
    const QString backup = info.path() + "/" + info.completeBaseName() + ".before-edits.xml";
    if (!QFileInfo::exists(backup) && !QFile::copy(path_, backup))
        throw DbError("Could not write the backup " + backup.toStdString() + ". The game text was not changed.");
    QSaveFile file(path_);
    if (!file.open(QIODevice::WriteOnly) || file.write(content_) != content_.size() || !file.commit())
        throw DbError("Could not write " + path_.toStdString() + ": " + file.errorString().toStdString());
}

} // namespace cdclient_manager
