#include "resolve_dialog.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>

namespace resource_manager {

namespace {
enum { kBase, kMine, kSources };  // then the result
QString qt(const std::string& s) { return QString::fromStdString(s); }
const QVariant* cell_of(const RowValues& row, const std::string& column) {
    for (const auto& [name, value] : row)
        if (name == column) return &value;
    return nullptr;
}
} // namespace

ResolveDialog::ResolveDialog(DbManager& db, Names& names, MergePlan& plan, QStringList sources, bool based, qsizetype item, QWidget* parent)
    : QDialog(parent), db_(db), names_(names), plan_(plan), sources_(std::move(sources)) {
    setWindowTitle("Resolve conflicts");
    resize(980, 620);
    qsizetype start = -1;
    for (size_t from = 0; from < plan_.items.size();) {
        Group g{from, from, false};
        bool open = false;
        for (; g.to < plan_.items.size() && plan_.items[g.to].table == plan_.items[from].table && plan_.items[g.to].key == plan_.items[from].key; ++g.to) {
            g.conflict |= plan_.items[g.to].conflict;
            open |= plan_.items[g.to].conflict && !plan_.items[g.to].decided;
        }
        const bool wanted = item >= static_cast<qsizetype>(g.from) && item < static_cast<qsizetype>(g.to);
        if (g.conflict || wanted) {
            if (start < 0 && (item < 0 ? open : wanted)) start = static_cast<qsizetype>(groups_.size());
            groups_.push_back(g);
        }
        from = g.to;
    }
    at_ = std::max<qsizetype>(start, 0);

    title_ = new QLabel;
    title_->setWordWrap(true);
    QFont bold = font();
    bold.setBold(true);
    title_->setFont(bold);
    table_ = new QTableWidget;
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setAlternatingRowColors(true);
    QStringList headers{"Made from", "Open database"};
    headers << sources_ << "Result";
    table_->setColumnCount(static_cast<int>(headers.size()));
    table_->setHorizontalHeaderLabels(headers);
    table_->setColumnHidden(kBase, !based);
    table_->horizontalHeader()->setSectionsClickable(true);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setToolTip("A click takes everything from this version");
    what_ = new QLabel;
    what_->setWordWrap(true);
    value_ = new QPlainTextEdit;
    value_->setMaximumHeight(110);
    value_->setTabChangesFocus(true);
    null_ = new QCheckBox("Empty (NULL)");
    note_ = new QLabel;
    note_->setWordWrap(true);
    before_ = new QPushButton("Previous");
    keep_ = new QPushButton("Leave as it is and go on");
    keep_->setToolTip("The result as shown is what you want");
    next_ = new QPushButton("Next conflict");
    auto* close = new QPushButton("Close");
    for (auto* b : {before_, keep_, next_, close}) b->setAutoDefault(false);

    connect(table_, &QTableWidget::cellClicked, this, &ResolveDialog::take);
    connect(table_, &QTableWidget::currentCellChanged, this, [this] { if (!filling_) show_editor(); });
    connect(table_->horizontalHeader(), &QHeaderView::sectionClicked, this, &ResolveDialog::take_all);
    connect(value_, &QPlainTextEdit::textChanged, this, [this] { if (!filling_) type(table_->currentRow(), value_->toPlainText()); });
    connect(null_, &QCheckBox::toggled, this, [this](bool on) { if (!filling_) type(table_->currentRow(), value_->toPlainText(), on); });
    connect(before_, &QPushButton::clicked, this, [this] { step(-1); });
    connect(next_, &QPushButton::clicked, this, [this] { step(1); });
    connect(keep_, &QPushButton::clicked, this, [this] {
        for (size_t i = groups_[static_cast<size_t>(at_)].from; i < groups_[static_cast<size_t>(at_)].to; ++i) decide(i);
        step(1);
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);

    auto* own = new QHBoxLayout;
    own->addWidget(what_, 1);
    own->addWidget(null_);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(note_, 1);
    for (auto* b : {before_, keep_, next_, close}) buttons->addWidget(b);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(title_);
    auto* help = new QLabel("Click a version to take it, or type the value you want below.");
    layout->addWidget(help);
    layout->addWidget(table_, 1);
    layout->addLayout(own);
    layout->addWidget(value_);
    layout->addLayout(buttons);
    if (!groups_.empty()) show_group();
}

void ResolveDialog::set_titles(std::map<size_t, QString> titles) {
    titles_ = std::move(titles);
    if (!groups_.empty()) show_title();
}

void ResolveDialog::show_title() {
    const size_t from = groups_[static_cast<size_t>(at_)].from;
    const MergeItem& first = plan_.items[from];
    const QString table = first.table == kGameText ? QString("Game text") : qt(first.table);
    if (const auto it = titles_.find(from); it != titles_.end()) {
        title_->setText(table + ": " + it->second);
        return;
    }
    QString key;
    for (const auto& [name, value] : first.key) key += (key.isEmpty() ? "" : ", ") + QString("%1 %2").arg(qt(name), DbManager::display(value));
    const QString called = first.table == kGameText ? QString() : names_.name(first.table, first.key.front().second.toLongLong());
    title_->setText(table + ": " + key + (called.isEmpty() ? "" : "  " + called));
}

int ResolveDialog::left() const {
    return static_cast<int>(std::count_if(plan_.items.begin(), plan_.items.end(), [](const MergeItem& i) { return i.conflict && !i.decided; }));
}

void ResolveDialog::step(int by) {
    const qsizetype to = at_ + by;
    if (to >= 0 && to < static_cast<qsizetype>(groups_.size())) {
        at_ = to;
        show_group();
    } else {
        show_results();
    }
}

void ResolveDialog::decide(size_t item) {
    plan_.items[item].decided = true;
    plan_.items[item].by_order = false;
}

QVariant ResolveDialog::version(const Line& line, int column, bool& there) const {
    const MergeItem& i = plan_.items[line.item];
    there = true;
    const MergeOption* option = nullptr;
    if (column >= kSources)
        for (const MergeOption& o : i.options)
            if (std::find(o.from.begin(), o.from.end(), column - kSources) != o.from.end()) option = &o;
    if (line.row) {
        const bool added = i.kind == MergeItem::Kind::Add;
        if (column == kBase) return i.has_base ? "there" : "not there";
        if (column == kMine) return i.has_mine ? "there" : "not there";
        return option ? QVariant(added ? "new" : "removed") : QVariant(added ? "not there" : "there");
    }
    if (i.kind == MergeItem::Kind::Edit) {
        if (column == kBase) return there = i.has_base, i.base;
        if (column == kMine) return i.mine;
        if (option) return option->value;
        return there = false, QVariant();  // the same as another version
    }
    const QVariant* v = option ? cell_of(option->row, line.column) : nullptr;
    there = v;
    return v ? *v : QVariant();
}

QVariant ResolveDialog::result(const Line& line) const {
    const MergeItem& i = plan_.items[line.item];
    const MergeOption* o = i.choice < 0 ? nullptr : &i.options[static_cast<size_t>(i.choice)];
    if (line.row) return i.kind == MergeItem::Kind::Add ? QVariant(o ? "new" : "not there") : QVariant(o ? "removed" : "there");
    if (i.kind == MergeItem::Kind::Edit) return o ? o->value : i.mine;
    const QVariant* v = o ? cell_of(o->row, line.column) : nullptr;
    return v ? *v : QVariant();
}

ColumnInfo ResolveDialog::info(const Line& line) const {
    for (const ColumnInfo& c : columns_)
        if (c.name == line.column) return c;
    return {line.column, ColumnInfo::Kind::Text};
}

QString ResolveDialog::shown(const Line& line, const QVariant& v) const {
    if (v.isValid()) return DbManager::display(v);
    return plan_.items[line.item].table == kGameText ? "no text" : "NULL";
}

void ResolveDialog::show_group() {
    const Group& g = groups_[static_cast<size_t>(at_)];
    const MergeItem& first = plan_.items[g.from];
    columns_.clear();
    if (first.table != kGameText) columns_ = db_.columns(first.table);
    lines_.clear();
    for (size_t i = g.from; i < g.to; ++i) {
        const MergeItem& item = plan_.items[i];
        if (item.kind == MergeItem::Kind::Edit) {
            lines_.push_back({i, item.column});
            continue;
        }
        lines_.push_back({i, {}, true});
        if (item.kind != MergeItem::Kind::Add) continue;
        std::vector<std::string> names;
        for (const MergeOption& o : item.options)
            for (const auto& [name, value] : o.row)
                if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
        for (const auto& name : names) lines_.push_back({i, name, false, cell_of(item.key, name) != nullptr});
    }
    show_title();

    filling_ = true;
    table_->clearContents();
    table_->setRowCount(static_cast<int>(lines_.size()));
    int start = -1;
    for (int r = 0; r < table_->rowCount(); ++r) {
        Line& line = lines_[static_cast<size_t>(r)];
        const MergeItem& item = plan_.items[line.item];
        table_->setVerticalHeaderItem(r, new QTableWidgetItem);
        QStringList different;
        for (int c = 0; c < table_->columnCount(); ++c) {
            auto* cell = new QTableWidgetItem;
            if (c + 1 < table_->columnCount()) {
                bool there = true;
                const QVariant v = version(line, c, there);
                cell->setText(!there ? "" : line.row ? v.toString() : shown(line, v));
                if (there && c >= kSources && !different.contains(cell->text())) different << cell->text();
                cell->setToolTip(cell->text());
            }
            table_->setItem(r, c, cell);
        }
        line.differs = item.conflict && (line.row || item.kind == MergeItem::Kind::Edit || different.size() > 1);
        // The first thing to decide
        if (start < 0 && line.differs && !line.key && (item.kind == MergeItem::Kind::Edit || !line.row)) start = r;
    }
    table_->resizeColumnsToContents();
    for (int c = 0; c < table_->columnCount(); ++c) table_->setColumnWidth(c, std::clamp(table_->columnWidth(c), 110, 300));
    table_->setCurrentCell(std::max(start, 0), table_->columnCount() - 1);
    filling_ = false;
    show_results();
    show_editor();
}

void ResolveDialog::show_results() {
    const int last = table_->columnCount() - 1;
    const QBrush taken = palette().brush(QPalette::Highlight), on_taken = palette().brush(QPalette::HighlightedText);
    for (int r = 0; r < table_->rowCount(); ++r) {
        const Line& line = lines_[static_cast<size_t>(r)];
        const MergeItem& item = plan_.items[line.item];
        const bool absent = item.kind == MergeItem::Kind::Add && item.choice < 0 && !line.row;
        const QVariant now = result(line);
        table_->verticalHeaderItem(r)->setText((!line.differs ? "" : item.decided ? "✓ " : "⚠ ") + (line.row ? QString("the row") : qt(line.column)));
        auto* cell = table_->item(r, last);
        cell->setText(absent ? "" : line.row ? now.toString() : shown(line, now));
        cell->setToolTip(cell->text());
        QFont bold = table_->font();
        bold.setBold(true);
        cell->setFont(bold);
        for (int c = kMine; c < last; ++c) {
            bool there = true;
            const QVariant v = version(line, c, there);
            const bool on = there && !absent && !(c == kMine && item.kind == MergeItem::Kind::Add && !line.row) && same_value(v, now);
            table_->item(r, c)->setBackground(on ? taken : QBrush());
            table_->item(r, c)->setForeground(on ? on_taken : QBrush());
        }
    }
    const Group& g = groups_[static_cast<size_t>(at_)];
    bool open = false;
    for (size_t i = g.from; i < g.to; ++i) open |= plan_.items[i].conflict && !plan_.items[i].decided;
    note_->setText(QString("%1 of %2. %3").arg(at_ + 1).arg(groups_.size()).arg(left() ? QString("%1 not decided yet").arg(left()) : QString("Every conflict is decided.")));
    before_->setEnabled(at_ > 0);
    next_->setEnabled(at_ + 1 < static_cast<qsizetype>(groups_.size()));
    keep_->setEnabled(open);
}

void ResolveDialog::show_editor(bool typing) {
    const int r = table_->currentRow();
    const bool any = r >= 0 && r < static_cast<int>(lines_.size());
    const Line line = any ? lines_[static_cast<size_t>(r)] : Line{0, {}, true};
    const bool absent = any && plan_.items[line.item].kind == MergeItem::Kind::Add && plan_.items[line.item].choice < 0;
    const bool can = any && !line.row && !line.key && !absent;
    const QVariant now = can ? result(line) : QVariant();
    filling_ = true;
    value_->setEnabled(can);
    null_->setEnabled(can);
    const QString text = now.isValid() ? DbManager::display(now) : QString();
    if (!typing && value_->toPlainText() != text) value_->setPlainText(text);
    null_->setChecked(can && !now.isValid());
    null_->setText(any && plan_.items[line.item].table == kGameText ? "No text" : "Empty (NULL)");
    const QString means = can && now.isValid() && plan_.items[line.item].table != kGameText ? names_.meaning(plan_.items[line.item].table, line.column, now) : QString();
    what_->setText(can ? "Result for " + qt(line.column) + (means.isEmpty() ? ":" : ": " + means) : line.key ? QString("The number of the row stays; it is what the versions have in common.") : absent ? QString("The row is not taken. Click a version of it first.") : QString("Whether the row is there."));
    filling_ = false;
}

void ResolveDialog::take(int r, int column) {
    if (r < 0 || r >= static_cast<int>(lines_.size()) || column < 0 || column + 1 >= table_->columnCount()) return;
    const Line line = lines_[static_cast<size_t>(r)];
    MergeItem& item = plan_.items[line.item];
    bool there = true;
    const QVariant v = version(line, column, there);
    if (line.row || (item.kind == MergeItem::Kind::Add && column < kSources)) {
        if (column == kBase) return;
        if (column == kMine) item.choice = -1;
        for (size_t o = 0; column >= kSources && o < item.options.size(); ++o)
            if (std::find(item.options[o].from.begin(), item.options[o].from.end(), column - kSources) != item.options[o].from.end()) item.choice = static_cast<int>(o);
        // A source without a word on it leaves it as it is
    } else if (line.key || !there) {
        return;
    } else {
        if (item.kind == MergeItem::Kind::Add && item.choice < 0)  // the rest of the row from there as well
            for (size_t o = 0; o < item.options.size(); ++o)
                if (std::find(item.options[o].from.begin(), item.options[o].from.end(), column - kSources) != item.options[o].from.end()) item.choice = static_cast<int>(o);
        set_result(item, line.column, v);
    }
    decide(line.item);
    show_results();
    show_editor();
}

void ResolveDialog::take_all(int column) {
    if (column < kMine || column + 1 >= table_->columnCount()) return;
    for (int r = 0; r < static_cast<int>(lines_.size()); ++r)
        if (lines_[static_cast<size_t>(r)].row || plan_.items[lines_[static_cast<size_t>(r)].item].kind == MergeItem::Kind::Edit) take(r, column);
}

bool ResolveDialog::type(int r, const QString& text, bool null) {
    if (r < 0 || r >= static_cast<int>(lines_.size())) return false;
    const Line line = lines_[static_cast<size_t>(r)];
    MergeItem& item = plan_.items[line.item];
    if (line.row || line.key || (item.kind == MergeItem::Kind::Add && item.choice < 0)) return false;
    try {
        QVariant v;
        if (!null) {
            v = DbManager::from_text(info(line), text);
            if (v.typeId() == QMetaType::QString && item.table != kGameText) db_.encoded(v.toString());  // letters the database has no room for
        }
        set_result(item, line.column, v);
        decide(line.item);
    } catch (const DbError& e) {
        what_->setText("⚠ " + qt(line.column) + ": " + QString::fromUtf8(e.what()) + " The result is still " + shown(line, result(line)) + ".");
        return false;
    }
    show_results();
    show_editor(table_->currentRow() == r && value_->toPlainText() == text);  // "1." is on its way to 1.5
    return true;
}

} // namespace resource_manager
