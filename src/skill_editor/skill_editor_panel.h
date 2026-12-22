#pragma once
// skill_editor_panel.h — Embeds the skill editor as a tab widget in cdclient-manager.
//
// skill_editor::MainWindow is a QMainWindow; embedding it inside a QWidget tab
// is done by wrapping it in a layout and hiding its menu/status bars (the host
// app owns those).  The panel forwards load_database() so the host can drive it
// from the shared CDClient path.

#include <QWidget>
#include <string>

namespace skill_editor { class MainWindow; }

namespace cdclient_manager {

class SkillEditorPanel : public QWidget {
    Q_OBJECT
public:
    explicit SkillEditorPanel(QWidget* parent = nullptr);

    void load_database(const std::string& path);

    skill_editor::MainWindow* inner() const { return inner_; }

signals:
    void status_message(const QString& msg);

private:
    skill_editor::MainWindow* inner_;
};

} // namespace cdclient_manager
