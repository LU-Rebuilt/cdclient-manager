#include "patch_log_panel.h"
#include "core/sysdiagrams_decoder.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSplitter>
#include <QGroupBox>
#include <QDateTime>

namespace resource_manager {

PatchLogPanel::PatchLogPanel(DbManager& db, QWidget* parent)
    : QWidget(parent), db_(db), patcher_(db) {

    patch_list_ = new QListWidget;
    connect(patch_list_, &QListWidget::itemClicked,
            this, &PatchLogPanel::on_patch_selected);

    sql_view_ = new QTextEdit;
    sql_view_->setReadOnly(true);
    sql_view_->setFont(QFont("monospace", 10));
    sql_view_->setPlaceholderText("Select a patch to view its SQL…");

    log_view_ = new QTextEdit;
    log_view_->setReadOnly(true);
    log_view_->setFont(QFont("monospace", 9));

    status_label_ = new QLabel;

    auto* apply_btn     = new QPushButton("Apply Selected");
    auto* apply_all_btn = new QPushButton("Apply All Pending");
    auto* check_btn     = new QPushButton("Check FK Integrity");
    connect(apply_btn,     &QPushButton::clicked, this, &PatchLogPanel::on_apply);
    connect(apply_all_btn, &QPushButton::clicked, this, &PatchLogPanel::on_apply_all);
    connect(check_btn,     &QPushButton::clicked, this, &PatchLogPanel::on_check_integrity);

    auto* btn_row = new QHBoxLayout;
    btn_row->addWidget(apply_btn);
    btn_row->addWidget(apply_all_btn);
    btn_row->addStretch();
    btn_row->addWidget(check_btn);

    auto* left = new QWidget;
    auto* llay = new QVBoxLayout(left);
    llay->addWidget(new QLabel("Registered Patches"));
    llay->addWidget(patch_list_);
    llay->addLayout(btn_row);

    auto* right_splitter = new QSplitter(Qt::Vertical);
    auto* sql_box = new QGroupBox("Patch SQL");
    auto* sql_lay = new QVBoxLayout(sql_box);
    sql_lay->addWidget(sql_view_);
    auto* log_box = new QGroupBox("Apply Log");
    auto* log_lay = new QVBoxLayout(log_box);
    log_lay->addWidget(log_view_);
    right_splitter->addWidget(sql_box);
    right_splitter->addWidget(log_box);

    auto* main_splitter = new QSplitter(Qt::Horizontal);
    main_splitter->addWidget(left);
    main_splitter->addWidget(right_splitter);
    main_splitter->setStretchFactor(1, 1);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(main_splitter);
    layout->addWidget(status_label_);
}

static QString violation_note(const PatchResult& r) {
    if (r.new_violations == 0) return {};
    return QString(" (%1 existing rows point to something that is not there; they are kept)").arg(r.new_violations);
}

void PatchLogPanel::refresh() {
    if (!db_.is_open()) return;
    patcher_.init();
    auto patches = patcher_.list_patches();
    patch_list_->clear();
    for (const auto& p : patches) {
        QString label = QString::fromStdString(p.name);
        if (p.applied)
            label += " ✓";
        else
            label += " (pending)";
        auto* item = new QListWidgetItem(label);
        item->setData(Qt::UserRole, QString::fromStdString(p.name));
        patch_list_->addItem(item);
    }
}

void PatchLogPanel::on_patch_selected(QListWidgetItem* item) {
    auto name = item->data(Qt::UserRole).toString().toStdString();
    for (const auto& p : patcher_.list_patches()) {
        if (p.name == name) {
            sql_view_->setPlainText(QString::fromStdString(p.sql));
            break;
        }
    }
}

void PatchLogPanel::on_apply() {
    auto* item = patch_list_->currentItem();
    if (!item) return;
    auto name = item->data(Qt::UserRole).toString().toStdString();
    register_fk_patches(db_, patcher_);  // made for the tables as they are now
    auto result = patcher_.apply_patch(name);
    if (result.success) {
        append_log("[OK] " + QString::fromStdString(name) + violation_note(result));
        emit patches_applied();
    } else {
        append_log(QString("[FAIL] %1: %2")
            .arg(QString::fromStdString(name))
            .arg(QString::fromStdString(result.error)));
    }
    refresh();
}

void PatchLogPanel::on_apply_all() {
    auto results = patcher_.apply_all([this] { register_fk_patches(db_, patcher_); });
    int ok = 0, fail = 0;
    for (const auto& r : results) {
        const QString name = QString::fromStdString(r.name);
        if (r.success) { ++ok; append_log("[OK] " + name + violation_note(r)); }
        else { ++fail; append_log("[FAIL] " + name + ": " + QString::fromStdString(r.error)); }
    }
    append_log(QString("Apply all: %1 applied, %2 failed").arg(ok).arg(fail));
    if (ok > 0) emit patches_applied();
    refresh();
}

void PatchLogPanel::on_check_integrity() {
    auto violations = patcher_.check_fk_integrity();
    if (violations.empty()) {
        append_log("FK integrity OK — no violations found.");
        status_label_->setText("FK integrity OK");
    } else {
        for (const auto& v : violations)
            append_log(QString("[VIOLATION] %1").arg(QString::fromStdString(v)));
        status_label_->setText(
            QString("%1 FK violation(s) found").arg(violations.size()));
    }
}

void PatchLogPanel::append_log(const QString& text) {
    auto ts = QDateTime::currentDateTime().toString("hh:mm:ss");
    log_view_->append(QString("[%1] %2").arg(ts, text));
}

} // namespace resource_manager
