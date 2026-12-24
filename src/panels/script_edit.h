#pragma once
// script_edit.h — a text editor for Lua: colors, line numbers, marks for problems, completion.

#include "core/scripts.h"

#include <QCompleter>
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>

namespace resource_manager {

class LuaColors : public QSyntaxHighlighter {
public:
    LuaColors(QTextDocument* document, bool dark) : QSyntaxHighlighter(document), dark_(dark) {}
    void set_dark(bool dark);

protected:
    void highlightBlock(const QString& text) override;

private:
    bool dark_;
};

class ScriptEdit : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit ScriptEdit(QWidget* parent = nullptr);
    void set_index(std::shared_ptr<const ScriptIndex> index) { index_ = std::move(index); }
    // A document of its own per script, so each keeps its undo steps. It belongs to the caller.
    static QTextDocument* make_document(const QString& text, QObject* parent);
    void show_document(QTextDocument* document);
    static QString text_of(const QTextDocument& document);  // all letters as they are; lines end with \n
    void set_problems(std::vector<ScriptProblem> problems);
    void go_to(int line);
    // The words offered at the cursor. pick: puts one in.
    Completion offered() const;
    void pick(const QString& word);
    void complete();  // shows them

    int numbers_width() const;
    void paint_numbers(QPaintEvent* event);
    bool dark() const { return palette().color(QPalette::Base).lightness() < 128; }

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void place_numbers();
    void mark();  // the line of the cursor and the problems

    std::shared_ptr<const ScriptIndex> index_;
    std::vector<ScriptProblem> problems_;
    QCompleter* completer_;
    QWidget* numbers_;
    LuaColors* colors_ = nullptr;
    QTextDocument* empty_;
};

} // namespace resource_manager
