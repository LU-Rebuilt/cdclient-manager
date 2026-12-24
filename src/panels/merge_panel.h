#pragma once
// merge_panel.h — "Merge": several CDClient databases beside the open one, and which of their
// changes it takes over.

#include "core/editor.h"
#include "core/merge.h"
#include "core/package.h"
#include "core/relations.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QWidget>
#include <map>
#include <memory>
#include <optional>

namespace resource_manager {

class MergePanel : public QWidget {
    Q_OBJECT
public:
    MergePanel(Editor& editor, Names& names, QWidget* parent = nullptr);

    void reload();  // another database was opened
    // .sqlite, the game's .fdb, or as a source also a package. An empty base: none.
    bool set_base(const QString& path);
    bool add_source(const QString& path);
    // The locale.xml of a source (from 0) or of the base (-1), where it is not beside the database.
    void set_text(int source, const QString& path);
    bool compare();
    // Take the version of a source (from 0), or keep the open database's (-1), for everything
    // under a row of the tree.
    void choose(QTreeWidgetItem* item, int source);
    void give_new_numbers();
    // The versions of one row side by side, to put the result together or type it. item: of the
    // plan; -1: the first conflict nobody decided yet.
    void resolve(qsizetype item = -1);
    bool merge();
    // The files of the sources with the new numbers, in a folder: a package as a whole, of a
    // database the scripts and zones of its client that change. The client itself stays as it is.
    bool save_files(const QString& folder);

    const MergePlan& plan() const { return plan_; }
    QTreeWidget* tree() const { return tree_; }

signals:
    void status_message(const QString& msg);

private:
    bool only_packages() const;
    std::string as_sqlite(const QString& path);
    void show_plan();
    void mark();
    void show_files();
    void forget();      // the comparison is out of date
    void start_over();  // other files, so nothing decided so far holds
    void remember();
    void recall();

    Editor& editor_;
    DbManager& db_;
    Names& names_;
    QTemporaryDir converted_;
    int files_ = 0;
    std::string base_;
    QString base_file_, base_text_;
    std::vector<MergeSource> sources_;
    std::vector<std::optional<ModPackage>> packages_;  // of each source, if it is one
    std::unique_ptr<QTemporaryDir> unpacked_;
    NewNumbers numbers_;
    MergePlan plan_;
    std::map<QString, std::optional<MergeOption>> decided_;  // what was chosen, for the next comparison; none: the open database's
    bool merging_ = false;

    QLineEdit* base_name_;
    QListWidget* list_;
    QLabel* about_;
    QCheckBox* only_conflicts_;
    QPushButton *remove_, *text_, *base_text_button_, *compare_, *renumber_, *save_files_, *resolve_, *merge_;
    QTreeWidget* tree_;
};

} // namespace resource_manager
