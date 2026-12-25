#include "levels_panel.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace resource_manager {

std::vector<Level> read_levels(DbManager& db) {
    std::vector<Level> out;
    db.query("SELECT rowid, id, requiredUScore FROM LevelProgressionLookup ORDER BY id;", [&](sqlite3_stmt* s) {
        Level l{sqlite3_column_int64(s, 0), sqlite3_column_int(s, 1), sqlite3_column_int64(s, 2), 0};
        l.step = out.empty() ? l.score : l.score - out.back().score;
        out.push_back(l);
    });
    return out;
}

void scale_steps(Batch& b, const std::vector<Level>& levels, int from, double factor) {
    if (!(factor > 0) || factor > 1000) throw DbError("The factor must be above 0 and at most 1000");
    qlonglong score = 0;
    for (const Level& l : levels) {
        score += l.number < from ? l.step : std::max<qlonglong>(std::llround(static_cast<double>(l.step) * factor), l.step > 0 ? 1 : 0);
        if (score > 2147483647) throw DbError("Level " + std::to_string(l.number) + " would need more than the game can count");
        if (score != l.score) b.set("LevelProgressionLookup", l.rowid, "requiredUScore", score);
    }
}

QString reward_text(DbManager& db, Names& names, int type, qlonglong value, int count) {
    (void)db;
    switch (type) {
        case 0: return names.name("Objects", value) + (count > 1 ? QString(" x %1").arg(count) : QString());
        case 1: return QString("emote %1").arg(names.name("Emotes", value));
        case 2: return QString("%1 more imagination").arg(value);
        case 3: return QString("%1 more life").arg(value);
        case 4: return QString("%1 more places in the backpack").arg(value);
        case 5: return QString("%1 more places for models").arg(value);
        case 6: return QString("%1 more places for behaviors").arg(value);
        case 7: return QString("%1 more coins in the wallet").arg(value);
        case 8: return QString("%1 more places in the vault").arg(value);
        case 9: return QString("runs at %1 % speed").arg(value / 5.0);  // 500 is the usual speed
        // Without them it is 4 life and 6 imagination
        case 11: return QString("comes back with %1 life after being smashed").arg(value);
        case 12: return QString("comes back with %1 imagination after being smashed").arg(value);
        default: return QString("reward of type %1: %2").arg(type).arg(value);
    }
}

// ---- the chart --------------------------------------------------------------

LevelChart::LevelChart(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(240);
    setMouseTracking(true);
}

void LevelChart::show_levels(std::vector<Level> levels, std::map<int, QString> rewards) {
    levels_ = std::move(levels);
    rewards_ = std::move(rewards);
    update();
}

QRectF LevelChart::plot() const { return QRectF(rect()).adjusted(74, 30, -14, -34); }

int LevelChart::level_at(QPointF at) const {
    const QRectF area = plot();
    if (levels_.empty() || at.x() < area.left() || at.x() >= area.right() || at.y() < area.top() || at.y() > height()) return 0;
    const auto i = static_cast<size_t>((at.x() - area.left()) / area.width() * static_cast<double>(levels_.size()));
    return levels_[std::min(i, levels_.size() - 1)].number;
}

void LevelChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    const QColor ink = palette().color(QPalette::Text);
    QColor quiet = ink, line = ink;
    quiet.setAlphaF(0.62f);
    line.setAlphaF(0.14f);
    const QRectF area = plot();
    p.setPen(ink);
    p.drawText(QRectF(area.left() - 60, 6, area.width() + 60, 18), Qt::AlignLeft | Qt::AlignVCenter,
               total_ ? "U-Score needed for each level" : "U-Score from the level before");
    if (levels_.empty()) return;

    auto value = [&](const Level& l) { return static_cast<double>(std::max<qlonglong>(total_ ? l.score : l.step, 0)); };
    double top = 1;
    for (const Level& l : levels_) top = std::max(top, value(l));
    // Round steps on the axis: 1, 2 or 5 times a power of ten
    const double rough = top / 4, power = std::pow(10, std::floor(std::log10(rough)));
    const double unit = std::max(1.0, power * (rough / power < 1.5 ? 1 : rough / power < 3.5 ? 2 : rough / power < 7.5 ? 5 : 10));
    top = std::ceil(top / unit) * unit;
    const QLocale numbers;
    for (double v = 0; v <= top + unit / 2; v += unit) {
        const double y = area.bottom() - v / top * area.height();
        p.setPen(QPen(line, 1));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        p.setPen(quiet);
        p.drawText(QRectF(0, y - 9, area.left() - 8, 18), Qt::AlignRight | Qt::AlignVCenter, numbers.toString(static_cast<qlonglong>(v)));
    }

    const double each = area.width() / static_cast<double>(levels_.size()), gap = each > 6 ? 2 : each > 3 ? 1 : 0;
    for (size_t i = 0; i < levels_.size(); ++i) {
        const Level& l = levels_[i];
        const double x = area.left() + static_cast<double>(i) * each, h = value(l) / top * area.height();
        QColor bar = palette().color(QPalette::Highlight);
        if (hover_ && hover_ != l.number && selected_ != l.number) bar.setAlphaF(0.55f);
        const QRectF box(x + gap / 2, area.bottom() - h, each - gap, h);
        QPainterPath shape;  // rounded at its end, square on the axis
        const double r = std::min({4.0, box.width() / 2, h});
        shape.moveTo(box.bottomLeft());
        shape.lineTo(box.left(), box.top() + r);
        shape.quadTo(box.topLeft(), QPointF(box.left() + r, box.top()));
        shape.lineTo(box.right() - r, box.top());
        shape.quadTo(box.topRight(), QPointF(box.right(), box.top() + r));
        shape.lineTo(box.bottomRight());
        shape.closeSubpath();
        p.fillPath(shape, bar);
        if (selected_ == l.number) {
            p.setPen(QPen(ink, 1.5));
            p.drawPath(shape);
        }
        if (rewards_.contains(l.number)) {  // something is given here
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            p.drawEllipse(QPointF(box.center().x(), area.bottom() + 7), 2.5, 2.5);
            p.setBrush(Qt::NoBrush);
        }
        if (l.number == 1 || l.number % 10 == 0) {
            p.setPen(quiet);
            p.drawText(QRectF(x - 20, area.bottom() + 12, each + 40, 18), Qt::AlignCenter, QString::number(l.number));
        }
    }
}

void LevelChart::mouseMoveEvent(QMouseEvent* event) {
    const int now = level_at(event->position());
    if (now != hover_) {
        hover_ = now;
        update();
    }
    const auto l = std::find_if(levels_.begin(), levels_.end(), [&](const Level& x) { return x.number == now; });
    if (l == levels_.end()) return QToolTip::hideText();
    const QLocale numbers;
    QString text = QString("Level %1\n%2 more\n%3 in all").arg(now).arg(numbers.toString(l->step), numbers.toString(l->score));
    if (const auto r = rewards_.find(now); r != rewards_.end()) text += "\nGives: " + r->second;
    QToolTip::showText(event->globalPosition().toPoint(), text, this);
}

void LevelChart::mousePressEvent(QMouseEvent* event) {
    if (const int now = level_at(event->position())) emit clicked(now);
}

void LevelChart::leaveEvent(QEvent*) {
    hover_ = 0;
    update();
}

// ---- the panel --------------------------------------------------------------

LevelsPanel::LevelsPanel(Editor& editor, Names& names, QWidget* parent) : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
    chart_ = new LevelChart;
    auto* total = new QCheckBox("Whole score");
    total->setToolTip("The score needed in all, instead of what each level adds");
    connect(total, &QCheckBox::toggled, chart_, &LevelChart::set_total);
    cap_ = new QLabel;

    from_ = new QSpinBox;
    from_->setRange(2, 100000);
    from_->setValue(2);
    factor_ = new QDoubleSpinBox;
    factor_->setRange(0.01, 1000);
    factor_->setDecimals(2);
    factor_->setSingleStep(0.1);
    factor_->setValue(1.5);
    auto* apply = new QPushButton("Apply");
    connect(apply, &QPushButton::clicked, this, [this] { scale(from_->value(), factor_->value()); });
    auto* add = new QPushButton("Add level");
    connect(add, &QPushButton::clicked, this, &LevelsPanel::add_level);

    table_ = new QTableWidget(0, 4);
    table_->setHorizontalHeaderLabels({"Level", "U-Score in all", "More than before", "Gives"});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    connect(table_, &QTableWidget::cellChanged, this, &LevelsPanel::cell_edited);
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (row < 0 || row >= static_cast<int>(levels_.size())) return;
        chart_->set_selected(levels_[static_cast<size_t>(row)].number);
        from_->setValue(std::max(levels_[static_cast<size_t>(row)].number, 2));
    });
    connect(chart_, &LevelChart::clicked, this, [this](int number) {
        for (int r = 0; r < static_cast<int>(levels_.size()); ++r)
            if (levels_[static_cast<size_t>(r)].number == number) table_->setCurrentCell(r, 1);
    });

    rewards_ = new QTreeWidget;
    rewards_->setHeaderLabels({"Level", "Gives"});
    rewards_->setRootIsDecorated(false);
    connect(rewards_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const qlonglong object = item->data(0, Qt::UserRole).toLongLong();
        if (object > 0) emit open_record("Objects", object);
    });

    auto* tools = new QHBoxLayout;
    tools->addWidget(total);
    tools->addWidget(cap_, 1);
    tools->addWidget(new QLabel("From level"));
    tools->addWidget(from_);
    tools->addWidget(new QLabel("on, each step x"));
    tools->addWidget(factor_);
    tools->addWidget(apply);
    tools->addWidget(add);
    auto* upper = new QWidget;
    auto* upper_layout = new QVBoxLayout(upper);
    upper_layout->setContentsMargins(0, 0, 0, 0);
    upper_layout->addLayout(tools);
    upper_layout->addWidget(chart_, 1);
    auto* lower = new QSplitter(Qt::Horizontal);
    lower->addWidget(table_);
    lower->addWidget(rewards_);
    lower->setSizes({640, 360});
    auto* both = new QSplitter(Qt::Vertical);
    both->addWidget(upper);
    both->addWidget(lower);
    both->setSizes({360, 420});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(both);

    auto* later = new QTimer(this);  // a cell may still be finishing its own edit
    later->setSingleShot(true);
    connect(later, &QTimer::timeout, this, &LevelsPanel::reload);
    connect(&editor_, &Editor::changed, this, [later](const std::vector<Change>& changes) {
        for (const Change& c : changes)
            if (c.table == "LevelProgressionLookup" || c.table == "Rewards" || c.table == "WorldConfig") return later->start();
    });
}

void LevelsPanel::reload() {
    levels_.clear();
    std::map<int, QString> gives;
    rewards_->clear();
    int cap = 0;
    if (db_.is_open()) {
        try {
            levels_ = read_levels(db_);
        } catch (const DbError&) {}
        try {
            db_.query("SELECT LevelID, RewardType, value, count FROM Rewards ORDER BY LevelID, rowid;", [&](sqlite3_stmt* s) {
                const int level = sqlite3_column_int(s, 0), type = sqlite3_column_int(s, 1);
                const qlonglong value = sqlite3_column_int64(s, 2);
                const QString text = reward_text(db_, names_, type, value, sqlite3_column_int(s, 3));
                gives[level] += (gives[level].isEmpty() ? "" : ", ") + text;
                auto* item = new QTreeWidgetItem(rewards_, {QString::number(level), text});
                item->setData(0, Qt::UserRole, type == 0 ? value : 0);
            });
        } catch (const DbError&) {}
        try {
            cap = db_.first("SELECT LevelCap FROM WorldConfig LIMIT 1;").toInt();
        } catch (const DbError&) {}
    }
    cap_->setText(cap > 0 ? QString("Players stop at level %1 (WorldConfig.LevelCap)").arg(cap) : QString());
    chart_->show_levels(levels_, gives);

    filling_ = true;
    const int row = table_->currentRow(), column = table_->currentColumn();
    table_->setRowCount(static_cast<int>(levels_.size()));
    for (int r = 0; r < table_->rowCount(); ++r) {
        const Level& l = levels_[static_cast<size_t>(r)];
        auto put = [&](int c, const QVariant& value, bool edit) {
            auto* item = new QTableWidgetItem;
            item->setData(Qt::EditRole, value);
            if (!edit) item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            table_->setItem(r, c, item);
        };
        put(0, l.number, false);
        put(1, l.score, true);
        put(2, l.step, r > 0);
        put(3, gives.contains(l.number) ? gives[l.number] : QString(), false);
    }
    if (row >= 0 && row < table_->rowCount()) table_->setCurrentCell(row, std::max(column, 0));
    filling_ = false;
}

void LevelsPanel::cell_edited(int row, int column) {
    if (filling_ || row < 0 || row >= static_cast<int>(levels_.size()) || (column != 1 && column != 2)) return;
    const Level& l = levels_[static_cast<size_t>(row)];
    bool ok = false;
    const qlonglong value = table_->item(row, column)->text().toLongLong(&ok);
    const qlonglong before = row > 0 ? levels_[static_cast<size_t>(row) - 1].score : 0;
    const bool done = ok && value >= 0 && editor_.run(QString("Level %1").arg(l.number), [&](Batch& b) {
        // The whole score: of this level alone. The step: every later level moves with it.
        if (column == 1) return b.set("LevelProgressionLookup", l.rowid, "requiredUScore", value);
        const qlonglong move = before + value - l.score;
        for (size_t i = static_cast<size_t>(row); i < levels_.size(); ++i) {
            if (levels_[i].score + move > 2147483647) throw DbError("That is more than the game can count");
            b.set("LevelProgressionLookup", levels_[i].rowid, "requiredUScore", levels_[i].score + move);
        }
    });
    if (!done) QTimer::singleShot(0, this, &LevelsPanel::reload);  // show what is stored
}

bool LevelsPanel::scale(int from, double factor) {
    return editor_.run(QString("Levels from %1 x %2").arg(from).arg(factor), [&](Batch& b) { scale_steps(b, levels_, from, factor); });
}

bool LevelsPanel::add_level() {
    return editor_.run("Add level", [&](Batch& b) {
        if (levels_.empty()) return void(b.insert("LevelProgressionLookup", {{"id", 1}, {"requiredUScore", 0}}));
        const Level& last = levels_.back();
        b.insert("LevelProgressionLookup", {{"id", last.number + 1}, {"requiredUScore", last.score + std::max<qlonglong>(last.step, 1)}});
    });
}

} // namespace resource_manager
