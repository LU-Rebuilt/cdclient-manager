#include "skill_editor_panel.h"
#include "src/main_window.h"  // the skill editor's

#include <QVBoxLayout>
#include <QStatusBar>

namespace cdclient_manager {

SkillEditorPanel::SkillEditorPanel(QWidget* parent)
    : QWidget(parent) {

    // skill_editor::MainWindow is a QMainWindow. Embedding a QMainWindow inside
    // another widget's layout does not work — its internal QMainWindowLayout only
    // renders correctly as a top-level window.
    //
    // Solution: construct the MainWindow as a hidden top-level, call show() so Qt
    // fully initialises its layout, then reparent its central widget into this panel.
    // The MainWindow itself stays alive (owned by this panel) so its data_, signals,
    // and undo stack remain valid — we just never show the outer shell.

    inner_ = new skill_editor::MainWindow;   // no parent = top-level
    inner_->show();                           // force Qt to build the layout tree
    inner_->hide();                           // immediately hide the outer shell

    auto* central = inner_->centralWidget();
    central->setParent(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(central);

    // Relay status messages to the host's status bar.
    connect(inner_->statusBar(), &QStatusBar::messageChanged,
            this, [this](const QString& msg) {
        if (!msg.isEmpty()) emit status_message(msg);
    });
}

void SkillEditorPanel::load_database(const std::string& path) {
    inner_->load_database(path);
}

} // namespace cdclient_manager
