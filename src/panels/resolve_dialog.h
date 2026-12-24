#pragma once
// resolve_dialog.h — one row of a merge at a time: every version of it side by side, and the
// result, which can be put together from them or typed.

#include "core/merge.h"
#include "core/relations.h"

#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <map>

namespace resource_manager {

class ResolveDialog : public QDialog {
    Q_OBJECT
public:
    // item: whose row to start with; -1: the first conflict nobody decided yet. Changes `plan` at once.
    ResolveDialog(DbManager& db, Names& names, MergePlan& plan, QStringList sources, bool based, qsizetype item = -1, QWidget* parent = nullptr);

    void set_titles(std::map<size_t, QString> titles);  // better ones, by the first item of a row

    int left() const;  // conflicts nobody decided yet
    // What a click on a version does: the line takes it. column: as in the table.
    void take(int line, int column);
    void take_all(int column);
    bool type(int line, const QString& text, bool null = false);  // false: not a value for that column
    void step(int by);
    QTableWidget* table() const { return table_; }

private:
    struct Line { size_t item; std::string column; bool row = false, key = false, differs = false; };  // row: whether it is there at all
    struct Group { size_t from, to; bool conflict; };

    void show_group();
    void show_title();
    void show_results();
    void show_editor(bool typing = false);
    void decide(size_t item);
    QVariant version(const Line& line, int column, bool& there) const;
    QVariant result(const Line& line) const;
    ColumnInfo info(const Line& line) const;
    QString shown(const Line& line, const QVariant& v) const;

    DbManager& db_;
    Names& names_;
    MergePlan& plan_;
    QStringList sources_;
    std::vector<Group> groups_;
    std::vector<Line> lines_;
    std::vector<ColumnInfo> columns_;  // of the table shown
    std::map<size_t, QString> titles_;
    qsizetype at_ = 0;
    bool filling_ = false;

    QLabel *title_, *what_, *note_;
    QTableWidget* table_;
    QPlainTextEdit* value_;
    QCheckBox* null_;
    QPushButton *before_, *next_, *keep_;
};

} // namespace resource_manager
