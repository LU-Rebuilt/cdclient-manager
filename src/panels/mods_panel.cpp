#include "mods_panel.h"
#include "core/client_files.h"
#include "core/package.h"
#include "core/zip_file.h"

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QVBoxLayout>

namespace cdclient_manager {

namespace {
struct Busy {
    Busy() { QApplication::setOverrideCursor(Qt::WaitCursor); }
    ~Busy() { QApplication::restoreOverrideCursor(); }
};
QString files(qsizetype n) { return n == 1 ? QString("1 file") : QString("%1 files").arg(n); }
} // namespace

ModsPanel::ModsPanel(DbManager& db, QWidget* parent) : QWidget(parent), db_(db) {
    about_ = new QLabel;
    about_->setWordWrap(true);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Mod", "Version", "By", ""});
    tree_->setAlternatingRowColors(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c : {1, 2, 3}) tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    install_ = new QPushButton("Install files of a package…");
    remove_ = new QPushButton("Take out");
    remove_->setToolTip("Brings back the files as they were before the mod");
    connect(install_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, "Install the files of a package", {}, "Packages (*.cdpackage *.zip);;All files (*)");
        if (!path.isEmpty()) install(path);
    });
    auto chosen = [this] {
        auto* item = tree_->currentItem();
        while (item && item->parent()) item = item->parent();
        return item ? item->data(0, Qt::UserRole).toString() : QString();
    };
    connect(remove_, &QPushButton::clicked, this, [=, this] { if (const QString id = chosen(); !id.isEmpty()) remove(id); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [=, this] { remove_->setEnabled(!chosen().isEmpty()); });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(install_);
    buttons->addWidget(remove_);
    buttons->addStretch();
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(about_);
    layout->addWidget(tree_, 1);
    layout->addLayout(buttons);
    reload();
}

void ModsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    reload();  // files can have changed meanwhile
}

void ModsPanel::reload() {
    tree_->clear();
    mods_.reset();
    install_->setEnabled(false);
    remove_->setEnabled(false);
    const QString res = db_.is_open() ? res_folder(db_.path()) : QString();
    if (res.isEmpty()) {
        about_->setText(db_.is_open() ? "The client's res folder is not known: choose it in the Preview tab of any object." : "No database is open.");
        return;
    }
    QStringList altered;
    try {
        mods_.emplace(QFileInfo(res).absolutePath());
        altered = mods_->altered();
    } catch (const DbError& e) {
        mods_.reset();
        about_->setText(QString::fromUtf8(e.what()));
        return;
    }
    install_->setEnabled(true);
    // The one that counts is on top
    for (auto m = mods_->mods().rbegin(); m != mods_->mods().rend(); ++m) {
        auto* item = new QTreeWidgetItem(tree_, {m->name, m->version, m->author, files(m->files.size())});
        item->setData(0, Qt::UserRole, m->id);
        for (auto f = m->files.begin(); f != m->files.end(); ++f) {
            auto* file = new QTreeWidgetItem(item, {f.key()});
            for (auto above = mods_->mods().rbegin(); above != m && file->text(3).isEmpty(); ++above)
                for (auto g = above->files.begin(); g != above->files.end(); ++g)
                    if (g.key().compare(f.key(), Qt::CaseInsensitive) == 0) file->setText(3, "covered by " + above->name);
            if (file->text(3).isEmpty() && altered.contains(f.key())) file->setText(3, "changed since");
        }
    }
    about_->setText(QString("The files of mods in %1. What they replace is kept in client_mods beside res, and comes back when a mod is taken out. Rows and texts of a package go in through the Merge tab.")
                        .arg(mods_->client()));
}

bool ModsPanel::install(const QString& path, bool ask) {
    reload();
    if (!mods_) {
        emit failed(about_->text());
        return false;
    }
    try {
        const ModPackage package = read_package_file(path);
        if (package.files.empty()) throw DbError("There are no files for a client in this package.");
        const ZipReader zip(path);
        QStringList names;
        for (const auto& f : package.files) names << f.name;
        if (ask) {
            ClientMods::Plan plan;
            {
                Busy busy;
                plan = mods_->plan(zip, names);
            }
            QStringList text{QString("%1 %2 puts %3 into %4.").arg(package.name, package.version, files(names.size()), mods_->client())};
            if (!plan.fresh.isEmpty()) text << QString("New: %1").arg(plan.fresh.size());
            if (!plan.replaces.isEmpty()) text << QString("In place of files of the client: %1").arg(plan.replaces.size());
            if (!plan.same.isEmpty()) text << QString("There already, and the same: %1").arg(plan.same.size());
            for (const auto& [file, mod] : plan.over) {
                if (text.size() > 12) {
                    text << "…";
                    break;
                }
                text << QString("In place of a file of %1: %2").arg(mod, file);
            }
            if (!package.refused.isEmpty()) text << "Left out: " + package.refused.mid(0, 6).join("; ") + (package.refused.size() > 6 ? "; …" : "");
            QMessageBox box(QMessageBox::Question, "Install files", text.join("\n"), QMessageBox::Cancel, this);
            box.addButton("Install", QMessageBox::AcceptRole);
            QStringList all;
            for (const QString& f : plan.replaces) all << "replaces  " + f;
            for (const QString& f : plan.fresh) all << "new  " + f;
            box.setDetailedText(all.join("\n"));
            if (box.exec() == QMessageBox::Cancel) return false;
        }
        Busy busy;
        mods_->install({"", package.name, package.version, package.author, {}}, zip, names);
        emit status_message(QString("Installed %1: %2.").arg(package.name, files(names.size())));
    } catch (const DbError& e) {
        reload();
        emit failed(QString::fromUtf8(e.what()));
        return false;
    }
    reload();
    return true;
}

bool ModsPanel::remove(const QString& chosen, bool ask) {
    if (!mods_) return false;
    const QString id = chosen;
    QString name;
    for (const auto& m : mods_->mods())
        if (m.id == id) name = m.name;
    if (ask && QMessageBox::question(this, "Take out", QString("Take the files of %1 out of the client? What they replaced comes back.\nIts rows in the database stay; undo or another merge changes those.").arg(name)) != QMessageBox::Yes)
        return false;
    QStringList aside;
    try {
        Busy busy;
        aside = mods_->remove(id);
    } catch (const DbError& e) {
        reload();
        emit failed(QString::fromUtf8(e.what()));
        return false;
    }
    reload();
    emit status_message(QString("Took out %1.").arg(name) + (aside.isEmpty() ? "" : QString(" %1 changed since the installation; that version is in client_mods/changed.").arg(files(aside.size()))));
    return true;
}

} // namespace cdclient_manager
