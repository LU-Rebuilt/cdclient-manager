#include "script_edit.h"

#include <QAbstractItemView>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QPainter>
#include <QPlainTextDocumentLayout>
#include <QScrollBar>
#include <QStringListModel>
#include <QTextBlock>

namespace resource_manager {

namespace {
class Numbers : public QWidget {
public:
    explicit Numbers(ScriptEdit* edit) : QWidget(edit), edit_(edit) {}
    QSize sizeHint() const override { return {edit_->numbers_width(), 0}; }

protected:
    void paintEvent(QPaintEvent* event) override { edit_->paint_numbers(event); }

private:
    ScriptEdit* edit_;
};
} // namespace

void LuaColors::set_dark(bool dark) {
    if (dark == dark_) return;
    dark_ = dark;
    rehighlight();
}

void LuaColors::highlightBlock(const QString& text) {
    using Kind = LuaToken::Kind;
    const QColor comment(dark_ ? "#7f9f7f" : "#4f7a4f"), string(dark_ ? "#e0a070" : "#a04010"), number(dark_ ? "#b0c8a0" : "#0b6b5a"), keyword(dark_ ? "#8ab4f8" : "#1a3fb0"),
        function(dark_ ? "#dcc878" : "#7a4b00"), object(dark_ ? "#80cbc4" : "#6a1b7a");
    // The state of a line that ends inside [==[: how many =, and whether it is a comment
    LuaLexer lexer(text);
    if (const int before = previousBlockState(); before > 0) {
        const bool ends = lexer.skip_long(before / 2 - 1);
        setFormat(0, static_cast<int>(lexer.at()), before % 2 ? comment : string);
        if (!ends) return setCurrentBlockState(before);
    }
    setCurrentBlockState(0);
    QString last;
    while (true) {
        const LuaToken t = lexer.next();
        if (t.kind == Kind::End) break;
        const int at = static_cast<int>(t.at), length = static_cast<int>(t.length);
        const QString word = text.mid(t.at, t.length);
        if (t.kind == Kind::Comment) setFormat(at, length, comment);
        if (t.kind == Kind::String) setFormat(at, length, string);
        if (t.kind == Kind::Number) setFormat(at, length, number);
        if (t.kind == Kind::Keyword) {
            QTextCharFormat bold;
            bold.setForeground(keyword);
            bold.setFontWeight(QFont::Bold);
            setFormat(at, length, bold);
        }
        if (t.kind == Kind::Name) {
            if (last == ":" || last == "function") setFormat(at, length, function);
            else if (word == "self" || word == "msg" || (word.size() > 1 && script_owner(word) == word)) setFormat(at, length, object);
        }
        if (t.open >= 0) setCurrentBlockState((t.open + 1) * 2 + (t.kind == Kind::Comment));
        last = word;
    }
}

ScriptEdit::ScriptEdit(QWidget* parent) : QPlainTextEdit(parent) {
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    setLineWrapMode(NoWrap);
    setTabStopDistance(4 * fontMetrics().horizontalAdvance(' '));
    numbers_ = new Numbers(this);
    completer_ = new QCompleter(new QStringListModel(this), this);
    completer_->setWidget(this);
    completer_->setCompletionMode(QCompleter::PopupCompletion);
    completer_->setMaxVisibleItems(12);
    connect(completer_, qOverload<const QString&>(&QCompleter::activated), this, &ScriptEdit::pick);
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { place_numbers(); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& area, int dy) {
        if (dy) numbers_->scroll(0, dy);
        else numbers_->update(0, area.y(), numbers_->width(), area.height());
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &ScriptEdit::mark);
    empty_ = make_document({}, this);
    show_document(nullptr);
}

QTextDocument* ScriptEdit::make_document(const QString& text, QObject* parent) {
    auto* document = new QTextDocument(parent);
    document->setDocumentLayout(new QPlainTextDocumentLayout(document));
    document->setDefaultFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    document->setPlainText(text);
    document->setModified(false);
    return document;
}

void ScriptEdit::show_document(QTextDocument* document) {
    completer_->popup()->hide();
    problems_.clear();
    delete colors_;
    setDocument(document ? document : empty_);
    setReadOnly(!document);
    setTabStopDistance(4 * fontMetrics().horizontalAdvance(' '));
    // Coloring is no edit
    const bool modified = this->document()->isModified();
    colors_ = new LuaColors(this->document(), dark());
    colors_->rehighlight();
    this->document()->setModified(modified);
    place_numbers();
    mark();
}

QString ScriptEdit::text_of(const QTextDocument& document) {
    // toPlainText() would turn no-break spaces into others
    return document.toRawText().replace(QChar::ParagraphSeparator, '\n');
}

void ScriptEdit::set_problems(std::vector<ScriptProblem> problems) {
    problems_ = std::move(problems);
    mark();
    numbers_->update();
}

void ScriptEdit::go_to(int line) {
    const QTextBlock block = document()->findBlockByNumber(std::clamp(line - 1, 0, document()->blockCount() - 1));
    setTextCursor(QTextCursor(block));
    centerCursor();
    setFocus();
}

void ScriptEdit::mark() {
    QList<QTextEdit::ExtraSelection> marks;
    if (!isReadOnly()) {
        QTextEdit::ExtraSelection line;
        line.format.setBackground(palette().color(QPalette::AlternateBase));
        line.format.setProperty(QTextFormat::FullWidthSelection, true);
        line.cursor = textCursor();
        line.cursor.clearSelection();
        marks << line;
    }
    for (const ScriptProblem& p : problems_) {
        const QTextBlock block = document()->findBlockByNumber(p.line - 1);
        if (!block.isValid()) continue;
        QTextEdit::ExtraSelection wave;
        wave.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
        wave.format.setUnderlineColor(p.error ? QColor("#e03030") : QColor("#d08a00"));
        wave.cursor = QTextCursor(block);
        wave.cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        marks << wave;
    }
    setExtraSelections(marks);
}

int ScriptEdit::numbers_width() const {
    return 14 + fontMetrics().horizontalAdvance('9') * std::max<int>(3, static_cast<int>(QString::number(blockCount()).size()));
}

void ScriptEdit::place_numbers() {
    setViewportMargins(numbers_width(), 0, 0, 0);
    const QRect r = contentsRect();
    numbers_->setGeometry(r.left(), r.top(), numbers_width(), r.height());
}

void ScriptEdit::paint_numbers(QPaintEvent* event) {
    QPainter p(numbers_);
    p.fillRect(event->rect(), palette().color(QPalette::AlternateBase));
    p.setFont(font());
    QColor ink = palette().color(QPalette::Text);
    ink.setAlphaF(0.55f);
    QTextBlock block = firstVisibleBlock();
    double top = blockBoundingGeometry(block).translated(contentOffset()).top();
    for (; block.isValid() && top <= event->rect().bottom(); block = block.next()) {
        const double height = blockBoundingRect(block).height();
        const int line = block.blockNumber() + 1;
        QColor color = ink;
        for (const ScriptProblem& each : problems_)
            if (each.line == line && (each.error || color == ink)) color = each.error ? QColor("#e03030") : QColor("#d08a00");
        p.setPen(color);
        p.drawText(QRectF(0, top, numbers_->width() - 7, height), Qt::AlignRight | Qt::AlignVCenter, QString::number(line));
        top += height;
    }
}

void ScriptEdit::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    place_numbers();
}

void ScriptEdit::changeEvent(QEvent* event) {
    QPlainTextEdit::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && colors_) {
        const bool modified = document()->isModified();
        colors_->set_dark(dark());
        document()->setModified(modified);
        mark();
    }
}

Completion ScriptEdit::offered() const {
    return index_ && !isReadOnly() ? complete_script(text_of(*document()), textCursor().position(), *index_) : Completion{textCursor().position(), {}};
}

void ScriptEdit::pick(const QString& word) {
    QTextCursor cursor = textCursor();
    const qsizetype from = offered().from;
    QString text = word;
    if (document()->characterAt(cursor.position()) == '(') text = text.section('(', 0, 0);
    cursor.setPosition(static_cast<int>(from), QTextCursor::KeepAnchor);
    cursor.insertText(text);
    setTextCursor(cursor);
}

void ScriptEdit::complete() {
    const Completion c = offered();
    if (c.words.isEmpty()) {
        completer_->popup()->hide();
        return;
    }
    static_cast<QStringListModel*>(completer_->model())->setStringList(c.words);
    completer_->setCompletionPrefix({});
    QRect at = cursorRect();
    at.translate(viewport()->pos());
    at.setWidth(completer_->popup()->sizeHintForColumn(0) + completer_->popup()->verticalScrollBar()->sizeHint().width() + 12);
    completer_->complete(at);
}

void ScriptEdit::keyPressEvent(QKeyEvent* event) {
    QAbstractItemView* popup = completer_->popup();
    if (popup->isVisible()) {
        const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (enter && popup->currentIndex().isValid()) return event->ignore();  // the popup takes it
        if (event->key() == Qt::Key_Tab) {
            const QModelIndex index = popup->currentIndex().isValid() ? popup->currentIndex() : completer_->completionModel()->index(0, 0);
            popup->hide();
            return pick(index.data().toString());
        }
        if (event->key() == Qt::Key_Escape) return event->ignore();
        if (enter) popup->hide();
    }
    if (event->key() == Qt::Key_Space && event->modifiers() == Qt::ControlModifier) return complete();
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !isReadOnly()) {
        // As far in as the line before
        QTextCursor cursor = textCursor();
        const QString line = cursor.block().text().left(cursor.positionInBlock());
        qsizetype in = 0;
        while (in < line.size() && (line[in] == ' ' || line[in] == '\t')) ++in;
        cursor.insertText("\n" + line.left(in));
        setTextCursor(cursor);
        ensureCursorVisible();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
    const QString typed = event->text();
    if (typed.isEmpty() || isReadOnly()) return;
    const QChar c = typed.back();
    const Completion now = c == ':' || c == '.' || c.isLetter() || popup->isVisible() ? offered() : Completion{};
    // After a : or . at once, else from the second letter on
    if (!now.words.isEmpty() && (c == ':' || c == '.' || c.isLetter() || popup->isVisible())) complete();
    else popup->hide();
}

} // namespace resource_manager
