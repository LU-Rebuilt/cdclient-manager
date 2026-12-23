#include "bulk_dialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLocale>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

namespace cdclient_manager {

using Kind = BulkOperation::Kind;

BulkDialog::BulkDialog(Editor& editor, std::vector<Column> columns, const QString& what, QWidget* parent)
    : QDialog(parent), editor_(editor), columns_(std::move(columns)) {
    setWindowTitle("Change many: " + what);
    resize(720, 620);
    column_ = new QComboBox;
    for (const Column& c : columns_) column_->addItem(c.title);
    kind_ = new QComboBox;
    kind_->addItem("Multiply by", static_cast<int>(Kind::Multiply));
    kind_->addItem("Add", static_cast<int>(Kind::Add));
    kind_->addItem("Set to", static_cast<int>(Kind::Set));
    kind_->addItem("Replace text", static_cast<int>(Kind::Replace));
    kind_->addItem("Empty (NULL)", static_cast<int>(Kind::Null));
    value_ = new QLineEdit;
    with_ = new QLineEdit;
    least_ = new QLineEdit;
    most_ = new QLineEdit;
    for (QLineEdit* e : {least_, most_}) e->setPlaceholderText("no limit");

    auto* how = new QHBoxLayout;
    how->addWidget(kind_);
    how->addWidget(value_, 1);
    with_row_ = new QWidget;
    auto* with_layout = new QHBoxLayout(with_row_);
    with_layout->setContentsMargins(0, 0, 0, 0);
    with_layout->addWidget(new QLabel("with"));
    with_layout->addWidget(with_, 1);
    how->addWidget(with_row_, 1);
    limits_ = new QWidget;
    auto* limits = new QHBoxLayout(limits_);
    limits->setContentsMargins(0, 0, 0, 0);
    limits->addWidget(new QLabel("at least"));
    limits->addWidget(least_);
    limits->addWidget(new QLabel("at most"));
    limits->addWidget(most_);
    auto* form = new QFormLayout;
    form->addRow("Column", column_);
    form->addRow("Change", how);
    form->addRow("Result", limits_);

    summary_ = new QLabel;
    summary_->setWordWrap(true);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Row", "Now", "Then"});
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setAlternatingRowColors(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    apply_ = buttons->addButton("Change", QDialogButtonBox::AcceptRole);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] { if (apply()) accept(); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(summary_);
    layout->addWidget(tree_, 1);
    layout->addWidget(buttons);

    auto* later = new QTimer(this);  // not on every letter: there can be thousands of rows
    later->setSingleShot(true);
    later->setInterval(250);
    connect(later, &QTimer::timeout, this, &BulkDialog::look);
    for (QLineEdit* e : {value_, with_, least_, most_}) connect(e, &QLineEdit::textChanged, later, qOverload<>(&QTimer::start));
    for (QComboBox* c : {column_, kind_}) connect(c, &QComboBox::currentIndexChanged, this, &BulkDialog::look);
    look();
}

BulkOperation BulkDialog::operation() const {
    BulkOperation op;
    op.kind = static_cast<Kind>(kind_->currentData().toInt());
    op.value = value_->text();
    op.with = with_->text();
    auto limit = [](const QLineEdit* e) -> std::optional<double> {
        const QString text = e->text().trimmed();
        if (text.isEmpty()) return {};
        bool ok = false;
        const double n = text.toDouble(&ok);
        if (!ok) throw DbError("\"" + e->text().toStdString() + "\" is not a number. Write 1500 or 1.5, without commas");
        return n;
    };
    if (op.kind == Kind::Add || op.kind == Kind::Multiply) {
        op.least = limit(least_);
        op.most = limit(most_);
    }
    return op;
}

void BulkDialog::choose(int column, const BulkOperation& op) {
    {
        const QSignalBlocker a(column_), b(kind_), c(value_), d(with_), e(least_), f(most_);
        column_->setCurrentIndex(column);
        kind_->setCurrentIndex(kind_->findData(static_cast<int>(op.kind)));
        value_->setText(op.value);
        with_->setText(op.with);
        least_->setText(op.least ? QString::number(*op.least) : QString());
        most_->setText(op.most ? QString::number(*op.most) : QString());
    }
    look();
}

void BulkDialog::look() {
    const Kind kind = static_cast<Kind>(kind_->currentData().toInt());
    const bool calculates = kind == Kind::Add || kind == Kind::Multiply;
    value_->setVisible(kind != Kind::Null);
    with_row_->setVisible(kind == Kind::Replace);
    limits_->setEnabled(calculates);
    plan_ = {};
    tree_->clear();
    apply_->setEnabled(false);
    apply_->setText("Change");
    if (column_->currentIndex() < 0) return;
    const Column& c = columns_[static_cast<size_t>(column_->currentIndex())];
    if ((calculates || kind == Kind::Replace) && value_->text().trimmed().isEmpty()) return summary_->setText(QString("%1 rows").arg(c.rows.size()));
    try {
        plan_ = plan_bulk(editor_.db(), c.rows, c.name, operation());
    } catch (const DbError& e) {
        return summary_->setText(QString::fromUtf8(e.what()));
    }
    const QLocale n;
    QStringList out{QString("%1 rows change").arg(n.toString(static_cast<qlonglong>(plan_.changes.size())))};
    if (plan_.same) out << QString("%1 stay as they are").arg(n.toString(plan_.same));
    if (plan_.unset) out << QString("%1 have no value and stay so").arg(n.toString(plan_.unset));
    constexpr size_t kShown = 2000;
    if (plan_.changes.size() > kShown) out << QString("the first %1 are shown").arg(n.toString(static_cast<int>(kShown)));
    summary_->setText(out.join(", ") + (c.note.isEmpty() ? "" : "\n" + c.note));
    QList<QTreeWidgetItem*> rows;
    for (size_t i = 0; i < std::min(plan_.changes.size(), kShown); ++i) {
        const BulkChange& change = plan_.changes[i];
        auto show = [](const QVariant& v) { return v.isValid() ? DbManager::display(v) : QString("NULL"); };
        rows << new QTreeWidgetItem(QStringList{change.row.label, show(change.before), show(change.after)});
    }
    tree_->addTopLevelItems(rows);
    apply_->setEnabled(!plan_.changes.empty());
    if (!plan_.changes.empty()) apply_->setText(QString("Change %1 rows").arg(n.toString(static_cast<qlonglong>(plan_.changes.size()))));
}

bool BulkDialog::apply() {
    look();  // with what was typed last
    return apply_bulk(editor_, plan_, QString("Change %1 in %2 rows").arg(QString::fromStdString(plan_.column)).arg(plan_.changes.size()));
}

} // namespace cdclient_manager
