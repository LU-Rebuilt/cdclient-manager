#include "simulator_panel.h"
#include "panels/picker.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

namespace cdclient_manager {

namespace {
// Sorted by the number behind the text
class Row : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override {
        const int c = treeWidget() ? treeWidget()->sortColumn() : 0;
        const QVariant a = data(c, Qt::UserRole), b = other.data(c, Qt::UserRole);
        return a.isValid() && b.isValid() ? a.toDouble() < b.toDouble() : QTreeWidgetItem::operator<(other);
    }
};
}

SimulatorPanel::SimulatorPanel(DbManager& db, Names& names, QWidget* parent) : QWidget(parent), db_(db), names_(names) {
    what_ = new QLabel("Choose something that drops loot, or a loot matrix");
    what_->setStyleSheet("font-weight:bold;");
    auto* choose = new QPushButton("Choose object…");
    connect(choose, &QPushButton::clicked, this, [this] {
        if (const auto id = pick(this, names_, "Objects", "id"); id && !set_object(*id)) {
            what_->setText(QString("%1 %2 drops nothing").arg(*id).arg(names_.name("Objects", *id)));
        }
    });
    matrix_ = new QSpinBox;
    matrix_->setRange(0, 10000000);
    connect(matrix_, &QSpinBox::editingFinished, this, [this] {
        if (matrix_->isVisible()) what_->setText(QString("Loot matrix %1").arg(matrix_->value()));
    });
    coins_ = new QSpinBox;
    coins_->setRange(0, 10000000);
    coins_->setSpecialValueText("none");
    coins_->setToolTip("CurrencyTable.currencyIndex");
    runs_ = new QSpinBox;
    runs_->setRange(1, 1000000);
    runs_->setSingleStep(1000);
    runs_->setValue(10000);
    runs_->setGroupSeparatorShown(true);
    auto* go = new QPushButton("Run");
    go->setDefault(true);
    connect(go, &QPushButton::clicked, this, &SimulatorPanel::run);
    auto* top = new QHBoxLayout;
    top->addWidget(what_, 1);
    top->addWidget(choose);
    top->addWidget(new QLabel("Loot matrix"));
    top->addWidget(matrix_);
    top->addWidget(new QLabel("Coins"));
    top->addWidget(coins_);
    top->addWidget(new QLabel("Times"));
    top->addWidget(runs_);
    top->addWidget(go);

    summary_ = new QLabel;
    summary_->setWordWrap(true);
    filter_ = new QLineEdit;
    filter_->setPlaceholderText("Find an item…");
    filter_->setClearButtonEnabled(true);
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString& text) {
        for (int i = 0; i < tree_->topLevelItemCount(); ++i) tree_->topLevelItem(i)->setHidden(!tree_->topLevelItem(i)->text(0).contains(text, Qt::CaseInsensitive));
    });
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Item", "Came", "Of the runs", "Expected", "Pieces", "Tries for 90 %", "Number"});
    tree_->headerItem()->setToolTip(3, "The computed chance of at least one, each time");
    tree_->headerItem()->setToolTip(5, "After this many tries, nine players in ten have had it");
    tree_->setRootIsDecorated(false);
    tree_->setAlternatingRowColors(true);
    tree_->setUniformRowHeights(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 7; ++c) tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) { emit open_record("Objects", item->text(6).toLongLong()); });
    auto* note = new QLabel("Drawn as DarkflameServer draws loot. Items for missions only and items given by scripts can differ.");
    note->setStyleSheet("color: gray;");
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(summary_);
    layout->addWidget(filter_);
    layout->addWidget(tree_, 1);
    layout->addWidget(note);
}

void SimulatorPanel::reload() {
    result_ = {};
    tree_->clear();
    summary_->clear();
}

bool SimulatorPanel::set_object(qlonglong object) {
    qlonglong matrix = 0, coins = 0;
    int level = 1;
    auto read = [&](const char* sql) {
        try {
            db_.query(sql, [&](sqlite3_stmt* s) {
                matrix = sqlite3_column_int64(s, 0);
                coins = sqlite3_column_int64(s, 1);
                level = std::max(sqlite3_column_int(s, 2), 1);
            }, {object});
        } catch (const DbError&) {}
    };
    if (db_.is_open()) read("SELECT d.LootMatrixIndex, d.CurrencyIndex, d.level FROM ComponentsRegistry c JOIN DestructibleComponent d ON d.id=c.component_id WHERE c.id=? AND c.component_type=7 LIMIT 1;");
    if (matrix <= 0 && coins <= 0 && db_.is_open())
        read("SELECT p.LootMatrixIndex, 0, 1 FROM ComponentsRegistry c JOIN PackageComponent p ON p.id=c.component_id WHERE c.id=? AND c.component_type=53 LIMIT 1;");
    if (matrix <= 0 && coins <= 0) return false;
    matrix_->setValue(static_cast<int>(std::max<qlonglong>(matrix, 0)));
    coins_->setValue(static_cast<int>(std::max<qlonglong>(coins, 0)));
    level_ = level;
    what_->setText(QString("%1  %2").arg(object).arg(names_.name("Objects", object)));
    reload();
    return true;
}

void SimulatorPanel::set_matrix(int matrix) {
    matrix_->setValue(matrix);
    coins_->setValue(0);
    level_ = 1;
    what_->setText(QString("Loot matrix %1").arg(matrix));
    reload();
}

void SimulatorPanel::run() {
    if (!db_.is_open()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString wrong;
    try {
        result_ = run_loot(db_, matrix_->value(), coins_->value(), level_, runs_->value(), seed_++);  // another one each time
    } catch (const DbError& e) {
        result_ = {};
        wrong = QString::fromUtf8(e.what());
    }
    QApplication::restoreOverrideCursor();
    const QLocale n;
    tree_->setSortingEnabled(false);
    tree_->clear();
    QList<QTreeWidgetItem*> rows;
    for (const LootRun::Item& i : result_.items) {
        const double seen = static_cast<double>(i.times) / result_.runs;
        const qlonglong tries = tries_for(i.expected);
        auto* row = new Row(QStringList{names_.name("Objects", i.lot), n.toString(i.times), chance_text(seen), chance_text(i.expected), n.toString(i.pieces),
                                        tries ? n.toString(tries) : "never", QString::number(i.lot)});
        const double values[] = {static_cast<double>(i.times), seen, i.expected, static_cast<double>(i.pieces), tries ? static_cast<double>(tries) : 1e18, static_cast<double>(i.lot)};
        for (int c = 1; c < 7; ++c) {
            row->setData(c, Qt::UserRole, values[c - 1]);
            row->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
        }
        rows << row;
    }
    tree_->addTopLevelItems(rows);
    tree_->sortByColumn(1, Qt::DescendingOrder);
    tree_->setSortingEnabled(true);
    emit filter_->textChanged(filter_->text());
    if (!result_.runs) return summary_->setText(wrong);
    QStringList out;
    const double runs = result_.runs;
    out << QString("%1 times:").arg(n.toString(result_.runs));
    if (result_.items.empty()) out << "no items at all,";
    else out << QString("%1 items each time on average, %2 of the runs without any,").arg(n.toString(static_cast<double>(result_.pieces) / runs, 'f', 2), chance_text(result_.empty / runs));
    out << (result_.most_coins > 0 ? QString("%1 coins on average (%2 to %3).").arg(n.toString(static_cast<double>(result_.coins) / runs, 'f', 1)).arg(result_.least_coins).arg(result_.most_coins)
                                   : QString("no coins."));
    summary_->setText(out.join(" "));
}

} // namespace cdclient_manager
