#include "locale_file.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace resource_manager {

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
        {"ZoneLoadingTips", "title", "Title", false},
        {"ZoneLoadingTips", "tip1", "Text 1", true},
        {"ZoneLoadingTips", "tip2", "Text 2", true},
        {"PropertyTemplate", "name", "Name", false},
        {"PropertyTemplate", "description", "Description", true},
    };
    return list;
}

QString phrase_id(const PhraseKind& kind, qlonglong key) {
    return QString("%1_%2_%3").arg(kind.table).arg(key).arg(kind.suffix);
}

QString backup_of_locale(const QString& path) {
    const QFileInfo info(path);
    return info.path() + "/" + info.completeBaseName() + ".before-edits.xml";
}

QString locale_beside(const QString& database) {
    const QString folder = QFileInfo(database).absolutePath();
    for (const QString& path : {folder + "/locale.xml", folder + "/../locale/locale.xml"})
        if (QFileInfo(path).isFile()) return QFileInfo(path).canonicalFilePath();
    return {};
}

void LocaleFile::load(const QString& path) {
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) throw DbError("Could not open " + path.toStdString());
    try {
        lu::assets::LocaleFile file(in.readAll().toStdString());
        QStringList languages;
        for (const auto& l : file.languages()) languages << QString::fromStdString(l);
        file_ = std::move(file);
        languages_ = languages;
        path_ = path;
    } catch (const lu::assets::LocaleError& e) {
        throw DbError(path.toStdString() + ": " + e.what());
    }
}

QString LocaleFile::text(const QString& id, const QString& language) const {
    const auto text = file_.text(id.toStdString(), language.toStdString());
    if (!text) return {};
    return text->empty() ? QString("") : QString::fromStdString(*text);
}

void LocaleFile::set(const QString& id, const QString& language, const QString& text) {
    try {
        file_.set(id.toStdString(), language.toStdString(), text.isNull() ? std::nullopt : std::optional(text.toStdString()));
    } catch (const lu::assets::LocaleError& e) {
        throw DbError(e.what());
    }
}

void LocaleFile::save() {
    const QString backup = backup_of_locale(path_);
    if (!QFileInfo::exists(backup) && !QFile::copy(path_, backup))
        throw DbError("Could not write the backup " + backup.toStdString() + ". The game text was not changed.");
    QSaveFile file(path_);
    if (!file.open(QIODevice::WriteOnly) || file.write(content().data(), static_cast<qint64>(content().size())) != static_cast<qint64>(content().size()) || !file.commit())
        throw DbError("Could not write " + path_.toStdString() + ": " + file.errorString().toStdString());
}

} // namespace resource_manager
