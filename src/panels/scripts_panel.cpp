#include "scripts_panel.h"
#include "core/client_files.h"
#include "core/client_mods.h"
#include "picker.h"
#include "record_panel.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QShortcut>
#include <QSplitter>
#include <QTextBlock>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace resource_manager {

namespace {
enum Role { FileRole = Qt::UserRole, LineRole, TableRole, KeyRole, RowRole };
enum Below { Problems, Functions, Find, UsedBy };
const char* const kServerNote = "A script for the server. The servers of today (DarkflameServer) have these scripts in C++ of their own, so what you change or add here does nothing there.";

QByteArray content(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QTreeWidget* make_list(const QStringList& columns, const std::vector<int>& widths) {
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels(columns);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setAlternatingRowColors(true);
    for (size_t i = 0; i < widths.size(); ++i) tree->setColumnWidth(static_cast<int>(i), widths[i]);
    return tree;
}
} // namespace

ScriptsPanel::ScriptsPanel(Editor& editor, Names& names, QWidget* parent) : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
    which_ = new QComboBox;
    which_->addItems({"All scripts", "Changed or new", "Not saved"});
    filter_ = new QLineEdit;
    filter_->setPlaceholderText("Name or folder…");
    filter_->setClearButtonEnabled(true);
    files_ = new QTreeWidget;
    files_->setHeaderHidden(true);
    files_->setUniformRowHeights(true);
    new_ = new QPushButton("New script…");
    connect(which_, &QComboBox::currentIndexChanged, this, &ScriptsPanel::filter_files);
    connect(filter_, &QLineEdit::textChanged, this, &ScriptsPanel::filter_files);
    connect(new_, &QPushButton::clicked, this, [this] { ask_new(); });
    connect(files_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item && !item->data(0, FileRole).toString().isEmpty()) open_script(item->data(0, FileRole).toString());
    });

    title_ = new QLabel;
    title_->setStyleSheet("font-weight:bold; font-size:14px;");
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    note_ = new QLabel;
    note_->setWordWrap(true);
    save_ = new QPushButton("Save");
    save_->setToolTip("Ctrl+S. Writes the file into the client; Edit > Undo takes it back. The client's own file is kept in client_mods beside res");
    discard_ = new QPushButton("Discard changes");
    discard_->setToolTip("Back to the text as it was saved last");
    connect(save_, &QPushButton::clicked, this, &ScriptsPanel::ask_save);
    connect(discard_, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, "Discard changes", "Go back to the text as it was saved last?") == QMessageBox::Yes) discard();
    });
    auto* shortcut = new QShortcut(QKeySequence::Save, this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, &ScriptsPanel::ask_save);
    edit_ = new ScriptEdit;
    checker_ = new QTimer(this);
    checker_->setSingleShot(true);
    checker_->setInterval(400);
    connect(checker_, &QTimer::timeout, this, &ScriptsPanel::check);
    connect(edit_, &QPlainTextEdit::textChanged, checker_, qOverload<>(&QTimer::start));

    lists_[Problems] = make_list({"Line", "What"}, {70});
    lists_[Functions] = make_list({"Function or message", "Used", "In scripts", "Example"}, {330, 60, 70});
    lists_[Find] = make_list({"Script", "Line", "Text"}, {380, 60});
    lists_[UsedBy] = make_list({"What", "Named in", "For"}, {380, 420});
    function_filter_ = new QLineEdit;
    function_filter_->setPlaceholderText("Search: bubble, onUse, msg.status, GAMEOBJ…");
    function_filter_->setClearButtonEnabled(true);
    connect(function_filter_, &QLineEdit::textChanged, this, &ScriptsPanel::fill_functions);
    find_ = new QLineEdit;
    find_->setPlaceholderText("Find in all scripts, then Enter");
    find_->setClearButtonEnabled(true);
    connect(find_, &QLineEdit::returnPressed, this, [this] { find(find_->text()); });
    auto with = [](QWidget* top, QWidget* list) {
        auto* page = new QWidget;
        auto* layout = new QVBoxLayout(page);
        layout->setContentsMargins(0, 4, 0, 0);
        layout->addWidget(top);
        layout->addWidget(list);
        return page;
    };
    below_ = new QTabWidget;
    below_->addTab(lists_[Problems], "Problems");
    below_->addTab(with(function_filter_, lists_[Functions]), "Functions and messages");
    below_->addTab(with(find_, lists_[Find]), "Find in all");
    below_->addTab(lists_[UsedBy], "Used by");
    lists_[Functions]->setToolTip("What the game's own scripts use. Double-click opens the example");
    connect(lists_[Problems], &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) { if (const int line = item->data(0, LineRole).toInt()) edit_->go_to(line); });
    for (int list : {Functions, Find})
        connect(lists_[list], &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
            if (const QString file = item->data(0, FileRole).toString(); !file.isEmpty()) open_script(file, item->data(0, LineRole).toInt());
        });
    connect(lists_[UsedBy], &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const std::string table = item->data(0, TableRole).toString().toStdString();
        const qlonglong key = item->data(0, KeyRole).toLongLong();
        if (table.empty()) {
            if (const QString file = item->data(0, FileRole).toString(); !file.isEmpty()) open_script(file, item->data(0, LineRole).toInt());
            return;
        }
        if (RecordPanel::shows(table)) {
            if (key > 0) emit open_record(table, key);
        } else if (const qlonglong row = item->data(0, RowRole).toLongLong()) {
            emit go_to_row(table, row);
        }
    });

    auto* left = new QWidget;
    auto* left_layout = new QVBoxLayout(left);
    left_layout->setContentsMargins(0, 0, 0, 0);
    left_layout->addWidget(which_);
    left_layout->addWidget(filter_);
    left_layout->addWidget(files_);
    left_layout->addWidget(new_);
    auto* top = new QHBoxLayout;
    top->addWidget(title_, 1);
    top->addWidget(discard_);
    top->addWidget(save_);
    auto* text = new QWidget;
    auto* text_layout = new QVBoxLayout(text);
    text_layout->setContentsMargins(0, 0, 0, 0);
    text_layout->addLayout(top);
    text_layout->addWidget(note_);
    text_layout->addWidget(edit_, 1);
    auto* right = new QSplitter(Qt::Vertical);
    right->addWidget(text);
    right->addWidget(below_);
    right->setStretchFactor(0, 1);
    right->setSizes({560, 220});
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({330, 1000});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(splitter);
    connect(&editor_, &Editor::changed, this, &ScriptsPanel::changed);
    show_title();
}

ScriptsPanel::~ScriptsPanel() { stop(); }

void ScriptsPanel::stop() {
    if (!thread_) return;
    disconnect(thread_, nullptr, this, nullptr);
    thread_->wait();  // it only reads, for a few seconds
    delete thread_;
    thread_ = nullptr;
}

void ScriptsPanel::wait() {
    if (!thread_) load();
    if (!thread_) return;
    thread_->wait();
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);  // what it left for this one
}

void ScriptsPanel::reload() {
    drop_all();
    stop();
    res_.clear();
    index_.reset();
    in_zones_.clear();
    uses_stale_ = true;
    files_->clear();
    if (isVisible()) load();
    show_title();
}

void ScriptsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    load();
    fill_uses();
}

void ScriptsPanel::load() {
    const QString res = db_.is_open() ? res_folder(db_.path()) : QString();
    if (res != res_ && unsaved().isEmpty()) {  // else the text belongs to the client before
        drop_all();
        stop();
        res_ = res;
        index_.reset();
        in_zones_.clear();
        if (!res.isEmpty()) {
            found_ = std::make_shared<int>(0);
            const auto zones = zone_folders(db_);
            thread_ = QThread::create([this, res, zones, found = found_] {
                auto index = ScriptIndex::read(res);
                QMetaObject::invokeMethod(this, [this, found, index] {
                    if (found != found_) return;  // of another client
                    index_ = index;
                    edit_->set_index(index_);
                    fill_functions();
                    check();
                }, Qt::QueuedConnection);
                auto in_zones = zone_script_uses(res, zones);
                QMetaObject::invokeMethod(this, [this, found, in_zones = std::move(in_zones)] {
                    if (found != found_) return;
                    in_zones_ = in_zones;
                    fill_uses();
                    show_title();
                }, Qt::QueuedConnection);
            });
            thread_->start(QThread::LowPriority);
        }
        fill_files();
    }
    show_title();
}

// --- Files ---

void ScriptsPanel::fill_files() {
    const QSignalBlocker block(files_);
    QSet<QString> open_folders;
    for (QTreeWidgetItemIterator it(files_); *it; ++it)
        if ((*it)->isExpanded() && filter_->text().isEmpty()) open_folders.insert((*it)->data(0, Qt::ToolTipRole).toString());
    files_->clear();
    QSet<QString> ours;
    if (!res_.isEmpty())
        try {
            const ClientMods mods(QFileInfo(res_).absolutePath());
            for (const auto& m : mods.mods())
                for (auto f = m.files.begin(); f != m.files.end(); ++f) ours.insert(f.key().toLower());
        } catch (const DbError&) {}
    QMap<QString, QTreeWidgetItem*> folders;
    QFont bold = files_->font();
    bold.setBold(true);
    QList<QTreeWidgetItem*> top;
    std::function<QTreeWidgetItem*(const QString&)> folder = [&](const QString& path) -> QTreeWidgetItem* {
        auto*& item = folders[path.toLower()];
        if (item) return item;
        auto* made = new QTreeWidgetItem({path.section('/', -1)});
        item = made;
        made->setToolTip(0, path);
        if (path.count('/') > 1) folder(path.section('/', 0, -2))->addChild(made);
        else top << made;
        return made;
    };
    for (const QString& file : script_files(res_)) {
        auto* item = new QTreeWidgetItem({file.section('/', -1)});
        item->setData(0, FileRole, file);
        item->setToolTip(0, file);
        const bool own = ours.contains("res/" + file.toLower());
        item->setData(0, LineRole, own);
        if (own) item->setFont(0, bold);
        if (file.count('/') > 1) folder(file.section('/', 0, -2))->addChild(item);
        else top << item;
    }
    files_->addTopLevelItems(top);
    for (QTreeWidgetItemIterator it(files_); *it; ++it)
        if (open_folders.contains((*it)->toolTip(0))) (*it)->setExpanded(true);
    // Folders before files
    std::function<void(QTreeWidgetItem*)> sort = [&](QTreeWidgetItem* parent) {
        auto items = parent->takeChildren();
        std::stable_partition(items.begin(), items.end(), [](QTreeWidgetItem* i) { return i->childCount() > 0; });
        parent->addChildren(items);
        for (auto* i : items) if (i->childCount()) sort(i);
    };
    QSet<QTreeWidgetItem*> expanded;
    for (QTreeWidgetItemIterator it(files_); *it; ++it) if ((*it)->isExpanded()) expanded.insert(*it);
    sort(files_->invisibleRootItem());
    for (auto* i : expanded) i->setExpanded(true);
    filter_files();
}

void ScriptsPanel::filter_files() {
    const QString text = filter_->text().trimmed().replace('\\', '/');
    const int which = which_->currentIndex();
    std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* item) {
        const QString file = item->data(0, FileRole).toString();
        bool seen = false;
        if (!file.isEmpty()) {
            const auto open = open_.find(script_key(file));
            const bool dirty = open != open_.end() && open->second.document->isModified();
            item->setText(0, file.section('/', -1) + (dirty ? "  •" : ""));
            seen = file.contains(text, Qt::CaseInsensitive) && (which == 0 || (which == 1 && item->data(0, LineRole).toBool()) || (which == 2 && dirty));
        }
        for (int i = 0; i < item->childCount(); ++i) seen |= show(item->child(i));
        item->setHidden(!seen);
        if (seen && item->childCount() && (!text.isEmpty() || which)) item->setExpanded(true);
        return seen;
    };
    for (int i = 0; i < files_->topLevelItemCount(); ++i) show(files_->topLevelItem(i));
}

bool ScriptsPanel::open_script(const QString& path, int line) {
    load();
    const QString key = script_key(path);
    if (key != current_ || !open_one()) {
        const QString file = key.isEmpty() ? QString() : client_file(res_, key);
        if (!open_.contains(key)) {
            if (file.isEmpty()) {
                emit status_message(res_.isEmpty() ? QString("The client's res folder is not known: choose it in the Preview tab of any object.")
                                                   : QString("%1 is not among the client's files%2").arg(path, path.contains("server", Qt::CaseInsensitive) ? ". It does not have all scripts of the server" : ""));
                return false;
            }
            // As it is spelled there. On Windows and macOS a file is found under any case
            QString name = file.mid(res_.size() + 1);
            for (const QString& f : script_files(res_)) if (script_key(f) == key) name = f;
            Open open{name, ScriptText(content(file)), nullptr};
            open.document = ScriptEdit::make_document(open.saved.text(), this);
            connect(open.document, &QTextDocument::modificationChanged, this, [this] {
                show_title();
                filter_files();
            });
            open_.emplace(key, std::move(open));
        }
        const QString before = std::exchange(current_, key);
        edit_->show_document(open_.at(key).document);
        // Unsaved text stays where it is
        if (const auto it = open_.find(before); before != key && it != open_.end() && !it->second.document->isModified()) close(before);
        for (QTreeWidgetItemIterator it(files_); *it; ++it)
            if (script_key((*it)->data(0, FileRole).toString()) == key) {
                const QSignalBlocker block(files_);
                files_->setCurrentItem(*it);
                files_->scrollToItem(*it);
            }
        check();
        fill_uses();
        show_title();
    }
    if (line > 0) edit_->go_to(line);
    return true;
}

void ScriptsPanel::close(const QString& key) {
    const auto it = open_.find(key);
    if (it == open_.end()) return;
    if (key == current_) {
        current_.clear();
        edit_->show_document(nullptr);
    }
    it->second.document->disconnect(this);
    it->second.document->deleteLater();
    open_.erase(it);
}

void ScriptsPanel::drop_all() {
    while (!open_.empty()) close(open_.begin()->first);
    problems_.clear();
    for (int list : {Problems, UsedBy}) lists_[list]->clear();
}

QStringList ScriptsPanel::unsaved() const {
    QStringList out;
    for (const auto& [key, open] : open_)
        if (open.document->isModified()) out << open.file;
    return out;
}

// --- Saving ---

bool ScriptsPanel::changed_outside(const Open& open) const {
    const QString path = res_ + "/" + open.file;
    return QFileInfo::exists(path) && content(path) != open.saved.bytes();
}

bool ScriptsPanel::save(bool over) {
    Open* open = open_one();
    if (!open) return false;
    if (!open->document->isModified()) return true;
    if (res_folder(db_.path()) != res_) {
        emit status_message("Not saved: another res folder was chosen since this script was opened. Choose the one before in the Preview tab of any object.");
        return false;
    }
    if (!over && changed_outside(*open)) {
        emit status_message("Not saved: another program changed this file since it was opened.");
        return false;
    }
    const QString file = open->file;
    QTextDocument* document = open->document;
    if (!editor_.run("Edit " + file.section('/', -1), [&](Batch& b) { b.put_file("res/" + file, open->saved.with(ScriptEdit::text_of(*document))); })) return false;
    // changed() has read it again. Not if it was typed back to what was there
    document->setModified(false);
    const bool wrong = !problems_.empty() && std::any_of(problems_.begin(), problems_.end(), [](const ScriptProblem& p) { return p.error; });
    emit status_message(wrong ? QString("Saved %1, but Lua cannot run it yet: see Problems").arg(file) : "Saved " + file);
    return true;
}

void ScriptsPanel::ask_save() {
    checker_->stop();
    check();
    Open* open = open_one();
    if (!open || !open->document->isModified()) return;
    const bool outside = changed_outside(*open);
    if (outside && QMessageBox::question(this, "Changed meanwhile", "Another program changed this file since it was opened. Write your text over it?") != QMessageBox::Yes) return;
    save(outside);
}

bool ScriptsPanel::save_all() {
    for (const QString& file : unsaved())
        if (!open_script(file) || !save()) return false;
    return true;
}

void ScriptsPanel::discard() {
    if (Open* open = open_one()) {
        const QString file = open->file;
        close(current_);
        if (!open_script(file)) show_title();
        filter_files();
    }
}

bool ScriptsPanel::may_leave() {
    const QStringList files = unsaved();
    if (files.isEmpty()) return true;
    QMessageBox box(QMessageBox::Question, "Scripts that are not saved", "The text of these scripts is not saved:\n\n" + files.mid(0, 12).join('\n') + (files.size() > 12 ? "\n…" : ""),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setDefaultButton(QMessageBox::Save);
    const int answer = box.exec();
    if (answer == QMessageBox::Save) {
        if (save_all()) return true;
        QMessageBox::warning(this, "Not saved", QString("%1 could not be saved. Its text is still there, in the Scripts tab.").arg(unsaved().value(0)));
        return false;
    }
    if (answer == QMessageBox::Discard) drop_all();
    show_title();
    return answer == QMessageBox::Discard;
}

// Here or in another tab, done or undone
void ScriptsPanel::changed(const std::vector<Change>& changes) {
    bool files = false;
    for (const Change& c : changes) {
        uses_stale_ |= c.table == "ScriptComponent" || c.table == "ComponentsRegistry" || c.table == "ZoneTable";
        if (c.kind != Change::Kind::File) continue;
        const QString key = script_key(QString::fromStdString(c.table));
        if (key.isEmpty()) continue;
        files = true;
        const auto it = open_.find(key);
        if (it == open_.end()) continue;
        Open& open = it->second;
        const QString path = client_file(res_, key);
        if (path.isEmpty()) {  // it was new, and that was undone
            if (!open.document->isModified()) close(key);
            else open.saved = ScriptText();
            continue;
        }
        const bool modified = open.document->isModified();
        open.saved = ScriptText(content(path));
        if (ScriptEdit::text_of(*open.document) == open.saved.text()) {
            open.document->setModified(false);
        } else if (!modified) {
            open.document->setPlainText(open.saved.text());
            open.document->setModified(false);
        }
    }
    if (!files && !uses_stale_) return;
    if (files) fill_files();
    if (isVisible()) fill_uses();
    show_title();
}

// --- New ones ---

bool ScriptsPanel::new_script(qlonglong object, const QString& name, const ScriptTemplate& from) {
    load();
    QString made;
    if (!editor_.run("New script " + name, [&](Batch& b) { made = resource_manager::new_script(b, object, name, from); })) return false;
    open_script(made);
    emit status_message(QString("Made %1").arg(made) + (object > 0 ? QString(" for object %1").arg(object) : QString()));
    return true;
}

void ScriptsPanel::ask_new(qlonglong object) {
    QDialog dialog(this);
    dialog.setWindowTitle("New script");
    auto* kind = new QComboBox;
    for (const ScriptTemplate& t : script_templates()) kind->addItem(t.title);
    auto* about = new QLabel;
    about->setWordWrap(true);
    auto* name = new QLineEdit;
    name->setPlaceholderText("my_script");
    auto* owner = new QLabel;
    auto* choose = new QPushButton("Choose…");
    auto* none = new QPushButton("None");
    auto* row = new QHBoxLayout;
    row->addWidget(owner, 1);
    row->addWidget(choose);
    row->addWidget(none);
    auto* note = new QLabel;
    note->setWordWrap(true);
    auto show = [&] {
        const ScriptTemplate& t = script_templates()[static_cast<size_t>(kind->currentIndex())];
        about->setText(QString::fromUtf8(t.about));
        owner->setText(object > 0 ? QString("%1  %2").arg(object).arg(names_.name("Objects", object)) : QString("none: only the file is made"));
        none->setEnabled(object > 0);
        QStringList text{"The file is made in res/scripts/mods."};
        if (object > 0) {
            const ObjectScripts has = scripts_of(db_, object);
            if (const QString old = t.server ? has.server : has.client; !old.isEmpty()) text << QString("It takes the place of %1.").arg(old);
            if (has.shared) text << "Other objects share the script component; this one gets its own.";
            text << "Players and the server need the changed database.";
        }
        if (t.server) text << kServerNote;
        note->setText(text.join(' '));
    };
    connect(kind, &QComboBox::currentIndexChanged, &dialog, show);
    connect(choose, &QPushButton::clicked, &dialog, [&] {
        if (const auto chosen = pick(&dialog, names_, "Objects", "id", object)) object = *chosen;
        show();
    });
    connect(none, &QPushButton::clicked, &dialog, [&] {
        object = 0;
        show();
    });
    if (object > 0) name->setText(QString("object_%1").arg(object));
    show();
    auto* form = new QFormLayout(&dialog);
    form->addRow("What it does:", kind);
    form->addRow("", about);
    form->addRow("Name:", name);
    form->addRow("For the object:", row);
    form->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(560, dialog.sizeHint().height());
    while (dialog.exec() == QDialog::Accepted)
        if (new_script(object, name->text(), script_templates()[static_cast<size_t>(kind->currentIndex())])) return;  // else it stays, with what was typed
}

// --- Below the text ---

void ScriptsPanel::check() {
    checker_->stop();
    const Open* open = open_one();
    problems_ = open ? check_script(ScriptEdit::text_of(*open->document), res_, index_.get()) : std::vector<ScriptProblem>();
    edit_->set_problems(problems_);
    auto* list = lists_[Problems];
    list->clear();
    for (const ScriptProblem& p : problems_) {
        auto* item = new QTreeWidgetItem(list, {QString::number(p.line), (p.error ? "Error: " : "") + p.text});
        item->setData(0, LineRole, p.line);
        item->setToolTip(1, p.text);
        if (p.error) item->setForeground(1, edit_->dark() ? QColor("#ff8a80") : QColor("#b00020"));
    }
    if (open && problems_.empty()) new QTreeWidgetItem(list, {"", "None. Lua 5.1, which the game uses, can read it."});
    below_->setTabText(Problems, problems_.empty() ? QString("Problems") : QString("Problems (%1)").arg(problems_.size()));
}

void ScriptsPanel::fill_functions() {
    auto* list = lists_[Functions];
    list->clear();
    if (!index_) return;
    const QStringList words = function_filter_->text().split(' ', Qt::SkipEmptyParts);
    QList<QTreeWidgetItem*> items;
    for (const auto& f : index_->facts()) {
        const QString title = f.title(), about = f.kind == ScriptIndex::Fact::Kind::Handler  ? QString("(%1)").arg(f.arguments.join(", "))
                                               : f.kind == ScriptIndex::Fact::Kind::Method && !f.arguments.isEmpty() ? QString("{%1}").arg(f.arguments.join(", "))
                                                                                                                      : QString();
        if (!std::all_of(words.begin(), words.end(), [&](const QString& w) { return title.contains(w, Qt::CaseInsensitive) || f.example.contains(w, Qt::CaseInsensitive); })) continue;
        auto* item = new QTreeWidgetItem({title, QString::number(f.count), QString::number(f.scripts), f.example});
        item->setData(0, FileRole, f.file);
        item->setData(0, LineRole, f.line);
        const QString tip = title + about + (f.results.isEmpty() ? QString() : "\ngives ." + f.results.join(", .")) + QString("\n\n%1\n%2, line %3").arg(f.example, f.file).arg(f.line);
        for (int c = 0; c < 4; ++c) item->setToolTip(c, tip);
        items << item;
    }
    list->addTopLevelItems(items);
}

void ScriptsPanel::find(const QString& text) {
    load();
    find_->setText(text);
    below_->setCurrentIndex(Find);
    auto* list = lists_[Find];
    list->clear();
    if (text.isEmpty()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto found = find_in_scripts(res_, text);
    QApplication::restoreOverrideCursor();
    for (const ScriptMatch& m : found) {
        auto* item = new QTreeWidgetItem(list, {m.file, QString::number(m.line), m.text});
        item->setData(0, FileRole, m.file);
        item->setData(0, LineRole, m.line);
    }
    if (found.empty()) new QTreeWidgetItem(list, {"Nothing found"});
    if (found.size() == 1000) new QTreeWidgetItem(list, {"… the first 1000 lines"});
}

void ScriptsPanel::fill_uses() {
    if (std::exchange(uses_stale_, false)) in_database_ = script_uses(db_);
    auto* list = lists_[UsedBy];
    list->clear();
    if (!open_one()) return;
    int count = 0;
    for (const auto* uses : {&in_database_, &in_zones_})
        for (const ScriptUse& u : *uses) {
            if (u.script != current_ || ++count > 500) continue;
            const QString name = u.key > 0 ? names_.name(u.table, u.key) : QString(), kind = u.table == "Objects" ? "Object" : u.table == "ZoneTable" ? "Zone" : QString::fromStdString(u.table);
            auto* item = new QTreeWidgetItem(list, {(u.key > 0 ? QString("%1 %2").arg(kind).arg(u.key) : kind) + (name.isEmpty() ? "" : ": " + name), u.where, u.server ? "Server" : u.client ? "Client" : ""});
            item->setToolTip(1, u.where);
            item->setData(0, TableRole, QString::fromStdString(u.table));
            item->setData(0, KeyRole, u.key);
            item->setData(0, RowRole, static_cast<qlonglong>(u.rowid));
        }
    // Scripts that need this one
    if (index_)
        for (const ScriptMatch& m : index_->needing(current_)) {
            if (++count > 500) break;
            auto* item = new QTreeWidgetItem(list, {m.file, QString("require, line %1").arg(m.line)});
            item->setToolTip(0, m.file);
            item->setData(0, FileRole, m.file);
            item->setData(0, LineRole, m.line);
        }
    if (count > 500) new QTreeWidgetItem(list, {QString("… and %1 more").arg(count - 500)});
    if (!count) new QTreeWidgetItem(list, {thread_ && thread_->isRunning() ? "Nothing in the database; the zones are still being read" : "Nothing names it"});
    below_->setTabText(UsedBy, count ? QString("Used by (%1)").arg(count) : QString("Used by"));
}

void ScriptsPanel::show_title() {
    const Open* open = open_one();
    const bool dirty = open && open->document->isModified();
    title_->setText(open ? open->file + (dirty ? "  •" : "") : res_.isEmpty() ? QString("The client's res folder is not known") : QString("Choose a script on the left"));
    save_->setEnabled(dirty);
    discard_->setEnabled(dirty);
    new_->setEnabled(!res_.isEmpty());
    QString note;
    if (res_.isEmpty()) note = "Choose it in the Preview tab of any object. The client must be unpacked.";
    else if (files_->topLevelItemCount() == 0) note = "The client has no folder res/scripts with scripts in it. Is it unpacked?";
    else if (open) {
        std::vector<ScriptUse> all = in_database_;
        all.insert(all.end(), in_zones_.begin(), in_zones_.end());
        if (only_for_server(open->file, all)) note = kServerNote;
    }
    note_->setText(note);
    note_->setVisible(!note.isEmpty());
}

} // namespace resource_manager
