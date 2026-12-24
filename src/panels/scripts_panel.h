#pragma once
// scripts_panel.h — the client's Lua scripts: read, change, check, and look up what they can do.

#include "core/relations.h"
#include "script_edit.h"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <map>

namespace resource_manager {

class ScriptsPanel : public QWidget {
    Q_OBJECT
public:
    ScriptsPanel(Editor& editor, Names& names, QWidget* parent = nullptr);
    ~ScriptsPanel() override;

    void reload();  // another database
    // path: as the database or a zone names it, or from res/. False: the client does not have it.
    bool open_script(const QString& path, int line = 0);
    // A new one from a template, for an object if it is above 0. It is then open.
    bool new_script(qlonglong object, const QString& name, const ScriptTemplate& from);
    void ask_new(qlonglong object = 0);
    // Writes the open one, as one undo step. Not over what another program wrote meanwhile, unless `over`.
    bool save(bool over = false);
    bool save_all();
    void discard();  // of the open one, what is not saved
    QStringList unsaved() const;
    // Asks what to do with unsaved text. False: stay.
    bool may_leave();
    void find(const QString& text);
    void check();  // now, not a moment after the last key
    void wait();   // until the scripts were read, for tests

    const QString& current() const { return current_; }
    ScriptEdit* edit() const { return edit_; }
    const std::vector<ScriptProblem>& problems() const { return problems_; }
    const QTreeWidget* list(int tab) const { return lists_[tab]; }  // below: problems, functions, find, used by
    QTreeWidget* files() const { return files_; }
    const ScriptIndex* index() const { return index_.get(); }

signals:
    void status_message(const QString& message);
    void open_record(const std::string& table, qlonglong key);
    void go_to_row(const std::string& table, int64_t rowid);

protected:
    void showEvent(QShowEvent* event) override;

private:
    struct Open {
        QString file;
        ScriptText saved;
        QTextDocument* document = nullptr;
    };
    void load();           // the files, and what they use if they are others now
    void fill_files();
    void filter_files();
    void fill_functions();
    void fill_uses();
    void show_title();
    void changed(const std::vector<Change>& changes);
    void close(const QString& key);
    void drop_all();
    void stop();
    bool changed_outside(const Open& open) const;
    void ask_save();
    Open* open_one() { const auto it = open_.find(current_); return it == open_.end() ? nullptr : &it->second; }

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    QString res_, current_;  // current_: script_key()
    std::map<QString, Open> open_;  // the one shown, and those with unsaved text
    std::shared_ptr<const ScriptIndex> index_;
    std::vector<ScriptUse> in_database_, in_zones_;
    bool uses_stale_ = true;
    std::vector<ScriptProblem> problems_;
    QThread* thread_ = nullptr;
    std::shared_ptr<int> found_;  // which reading of the files counts

    QLineEdit *filter_, *find_, *function_filter_;
    QComboBox* which_;
    QTreeWidget* files_;
    QLabel *title_, *note_;
    QPushButton *new_, *save_, *discard_;
    ScriptEdit* edit_;
    QTabWidget* below_;
    QTreeWidget* lists_[4];
    QTimer* checker_;
};

} // namespace resource_manager
