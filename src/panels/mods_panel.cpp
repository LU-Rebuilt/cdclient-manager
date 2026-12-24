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
#include <algorithm>
#include <map>

namespace resource_manager {

namespace {
struct Busy {
    Busy() { QApplication::setOverrideCursor(Qt::WaitCursor); }
    ~Busy() { QApplication::restoreOverrideCursor(); }
};
QString files(qsizetype n) { return n == 1 ? QString("1 file") : QString("%1 files").arg(n); }
} // namespace

ModsPanel::ModsPanel(Editor& editor, QWidget* parent) : QWidget(parent), editor_(editor), db_(editor.db()) {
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
    remove_->setToolTip("Its rows and texts go out of the database, its files out of the client, and what they replaced comes back");
    connect(install_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, "Install the files of a package", {}, "Packages (*.cdpackage *.zip);;All files (*)");
        if (!path.isEmpty()) install(path);
    });
    auto chosen = [this] {
        auto* item = tree_->currentItem();
        while (item && item->parent()) item = item->parent();
        return item ? item->data(0, Qt::UserRole).toString() : QString();
    };
    connect(remove_, &QPushButton::clicked, this, [=, this] { if (const QString name = chosen(); !name.isEmpty()) remove(name); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, [=, this] { remove_->setEnabled(!chosen().isEmpty()); });
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(install_);
    buttons->addWidget(remove_);
    buttons->addStretch();
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(about_);
    layout->addWidget(tree_, 1);
    layout->addLayout(buttons);
    connect(&editor_, &Editor::changed, this, [this](const std::vector<Change>& changes) {
        if (isVisible() && std::any_of(changes.begin(), changes.end(), [](const Change& c) { return c.kind == Change::Kind::File || c.table == "_mods"; })) reload();
    });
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
    if (!db_.is_open()) {
        about_->setText("No database is open.");
        return;
    }
    const QString res = res_folder(db_.path());
    QStringList altered, about;
    if (res.isEmpty()) {
        about << "The client's res folder is not known, so only the database is looked at: choose it in the Preview tab of any object.";
    } else
        try {
            mods_.emplace(QFileInfo(res).absolutePath());
            altered = mods_->altered();
            about << QString("The mods in the open database and in the files of %1. What their files replace is kept in client_mods beside res, and comes back when a mod is taken out.").arg(mods_->client());
        } catch (const DbError& e) {
            mods_.reset();
            about << QString::fromUtf8(e.what());
        }
    install_->setEnabled(mods_.has_value());
    // The one that counts is on top
    std::map<QString, QTreeWidgetItem*> by_name;
    if (mods_)
        for (auto m = mods_->mods().rbegin(); m != mods_->mods().rend(); ++m) {
            auto* item = new QTreeWidgetItem(tree_, {m->name, m->version, m->author, files(m->files.size())});
            item->setData(0, Qt::UserRole, m->name);
            by_name[m->name] = item;
            for (auto f = m->files.begin(); f != m->files.end(); ++f) {
                auto* file = new QTreeWidgetItem(item, {f.key()});
                for (auto above = mods_->mods().rbegin(); above != m && file->text(3).isEmpty(); ++above)
                    for (auto g = above->files.begin(); g != above->files.end(); ++g)
                        if (g.key().compare(f.key(), Qt::CaseInsensitive) == 0) file->setText(3, "covered by " + above->name);
                if (file->text(3).isEmpty() && altered.contains(f.key())) file->setText(3, "changed since");
            }
        }
    const auto merged = db_mods(db_);
    for (auto m = merged.rbegin(); m != merged.rend(); ++m) {
        auto*& item = by_name[m->package.name];
        if (!item) {
            item = new QTreeWidgetItem(tree_, {m->package.name, m->package.version, m->package.author});
            item->setData(0, Qt::UserRole, m->package.name);
        }
        const QString rows = QString("%1 rows, %2 texts").arg(m->package.rows.size()).arg(m->package.texts.size());
        item->setText(3, rows + (item->text(3).isEmpty() ? QString() : ", " + item->text(3)));
        item->setToolTip(0, m->package.about);
        // By table
        std::map<std::string, int> tables;
        for (const auto& x : m->package.rows) ++tables[x.table];
        int at = 0;
        for (const auto& [table, count] : tables) item->insertChild(at++, new QTreeWidgetItem({QString::fromStdString(table), "", "", QString("%1 rows").arg(count)}));
    }
    if (tree_->topLevelItemCount() == 0) about << "There are none yet. The Merge tab puts packages in.";
    about_->setText(about.join("\n"));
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
            if (!plan.joined.isEmpty()) text << QString("Scenes of zones that are changed already, and get both changes: %1").arg(plan.joined.size());
            if (!plan.stays.isEmpty()) text << QString("Changed by you in this program, which stays: %1").arg(plan.stays.mid(0, 6).join(", ") + (plan.stays.size() > 6 ? ", …" : ""));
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
    const QString name = chosen;  // the tree is filled again
    reload();                     // an undo can have changed files meanwhile
    QString id;
    if (mods_) for (const auto& m : mods_->mods()) if (m.name == name) id = m.id;
    const auto merged = db_mods(db_);
    const bool in_database = std::any_of(merged.begin(), merged.end(), [&](const DbMod& m) { return m.package.name == name; });
    if (id.isEmpty() && !in_database) return false;
    if (ask) {
        QStringList what;
        if (in_database) what << "Its rows and texts go out of the database, and what they changed gets its value from before. That can be undone.";
        if (id == ClientMods::kOwn) what << "Everything you changed in files with this program gets its version from before, such as what you put into zones. Save it as a package first if you want to keep it.";
        else if (!id.isEmpty()) what << "Its files go out of the client, and what they replaced comes back. Undo does not bring them again.";
        if (QMessageBox::question(this, "Take out", QString("Take %1 out?\n").arg(name) + what.join("\n")) != QMessageBox::Yes) return false;
    }
    TakenOut rows;
    QStringList aside;
    // The database first: it can say no as a whole
    if (in_database && !editor_.run("Take out " + name, [&](Batch& b) { rows = take_out(b, name); })) return false;
    if (!id.isEmpty())
        try {
            Busy busy;
            aside = mods_->remove(id);
        } catch (const DbError& e) {
            reload();
            emit failed(QString::fromUtf8(e.what()));
            return false;
        }
    reload();
    if (!rows.kept.isEmpty()) about_->setText(about_->text() + "\nChanged since " + name + " came, so left as it was: " + rows.kept.mid(0, 12).join("; ") + (rows.kept.size() > 12 ? "; …" : ""));
    emit status_message(QString("Took out %1.").arg(name) + (in_database ? QString(" %1 rows, %2 texts.").arg(rows.rows).arg(rows.texts) : QString()) +
                        (aside.isEmpty() ? "" : QString(" %1 changed since the installation; that version is in client_mods/changed.").arg(files(aside.size()))));
    return true;
}

} // namespace resource_manager
