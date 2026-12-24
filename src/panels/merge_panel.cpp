#include "merge_panel.h"
#include "core/client_files.h"
#include "core/fdb_files.h"
#include "core/number_files.h"
#include "core/zip_file.h"
#include "resolve_dialog.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>
#include <map>
#include <set>

namespace resource_manager {

namespace {
enum Role { FromRole = Qt::UserRole, ToRole, LeafRole, NameRole };  // the items of the plan under a row; whether it is one of them, and its text
enum { kWhere, kBase, kMine, kSources };
constexpr size_t kShown = 1500;  // rows per table

QString shown(const QVariant& v) { return v.isValid() ? DbManager::display(v) : "NULL"; }

struct Busy {
    Busy() { QApplication::setOverrideCursor(Qt::WaitCursor); }
    ~Busy() { QApplication::restoreOverrideCursor(); }
};
QString counted(qulonglong n, const char* one, const char* many) { return QString("%1 %2").arg(n).arg(n == 1 ? one : many); }
// The client a database belongs to, by where it is; not the one chosen for the open database
QString client_of(const QString& database) {
    const QString beside = QFileInfo(database).absolutePath();
    for (const QString& folder : {beside, beside + "/res", beside + "/../res"})
        if (is_res_folder(folder)) return QDir(folder).canonicalPath();
    return {};
}
void write_bytes(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).path());
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.flush()) throw DbError("Could not write " + path.toStdString() + ": " + out.errorString().toStdString());
}
const char* const kFiles = "CDClient databases (*.sqlite *.db *.fdb);;All files (*)";
const char* const kSourceFiles = "CDClient databases and packages (*.sqlite *.db *.fdb *.cdpackage);;All files (*)";
} // namespace

MergePanel::MergePanel(Editor& editor, Names& names, QWidget* parent) : QWidget(parent), editor_(editor), db_(editor.db()), names_(names) {
    base_name_ = new QLineEdit;
    base_name_->setReadOnly(true);
    auto* choose_base = new QPushButton("Choose…");
    auto* no_base = new QPushButton("None");
    base_text_button_ = new QPushButton("Game text…");
    base_text_button_->setToolTip("Its locale.xml, if that is not beside it or in ../locale");
    text_ = new QPushButton("Game text…");
    text_->setToolTip("The locale.xml of the chosen database, if that is not beside it or in ../locale");
    auto ask_text = [this](int source) {
        const QString path = QFileDialog::getOpenFileName(this, "Its game text", {}, "locale.xml (*.xml)");
        if (!path.isEmpty()) set_text(source, path);
    };
    connect(base_text_button_, &QPushButton::clicked, this, [=] { ask_text(-1); });
    connect(text_, &QPushButton::clicked, this, [=, this] { if (list_->currentRow() >= 0) ask_text(list_->currentRow()); });
    list_ = new QListWidget;
    list_->setMaximumHeight(170);
    auto* add = new QPushButton("Add files…");
    remove_ = new QPushButton("Remove");
    up_ = new QPushButton("Up");
    down_ = new QPushButton("Down");
    for (auto* b : {up_, down_}) b->setToolTip("Later in the list wins, if you let the order decide a conflict. Files are installed in this order too.");
    compare_ = new QPushButton("Compare");
    with_files_ = new QCheckBox;
    with_files_->setChecked(true);
    order_ = new QPushButton;
    order_->setToolTip("For every conflict not decided yet, the version that is last in the list is taken, also over the open database's");
    about_ = new QLabel;
    about_->setWordWrap(true);
    about_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    only_conflicts_ = new QCheckBox("Only conflicts");
    renumber_ = new QPushButton;
    renumber_->setToolTip("The first database that has a number keeps it. In the others the thing gets a free number, there and in the rows that refer to it.");
    save_files_ = new QPushButton("Save files with the new numbers…");
    save_files_->setToolTip("Scripts, triggers and zones name skills by number as well. Saves the packages, and the files of the other databases' clients that change, with the new numbers.");
    resolve_ = new QPushButton;
    resolve_->setToolTip("One row after another, with every version side by side: take one, mix them, or type a value of your own. A double-click on a change opens it there.");
    merge_ = new QPushButton;
    tree_ = new QTreeWidget;
    tree_->setAlternatingRowColors(true);
    tree_->setSelectionMode(QAbstractItemView::NoSelection);

    connect(choose_base, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, "The database the others were made from", {}, kFiles);
        if (!path.isEmpty()) set_base(path);
    });
    connect(no_base, &QPushButton::clicked, this, [this] { set_base({}); });
    connect(add, &QPushButton::clicked, this, [this] {
        for (const QString& path : QFileDialog::getOpenFileNames(this, "Databases and packages to compare and merge", {}, kSourceFiles)) add_source(path);
    });
    connect(remove_, &QPushButton::clicked, this, [this] {
        const int row = list_->currentRow();
        if (row < 0) return;
        delete list_->takeItem(row);
        sources_.erase(sources_.begin() + row);
        packages_.erase(packages_.begin() + row);
        made_.erase(made_.begin() + row);
        show_files();
        start_over();
    });
    connect(up_, &QPushButton::clicked, this, [this] { move(list_->currentRow(), -1); });
    connect(down_, &QPushButton::clicked, this, [this] { move(list_->currentRow(), 1); });
    connect(order_, &QPushButton::clicked, this, &MergePanel::decide_by_order);
    connect(with_files_, &QCheckBox::toggled, this, &MergePanel::mark);
    connect(compare_, &QPushButton::clicked, this, &MergePanel::compare);
    connect(only_conflicts_, &QCheckBox::toggled, this, &MergePanel::show_plan);
    connect(renumber_, &QPushButton::clicked, this, &MergePanel::give_new_numbers);
    connect(save_files_, &QPushButton::clicked, this, [this] {
        const QString folder = QFileDialog::getExistingDirectory(this, "Where to save the files");
        if (!folder.isEmpty()) save_files(folder);
    });
    connect(resolve_, &QPushButton::clicked, this, [this] { resolve(); });
    connect(merge_, &QPushButton::clicked, this, &MergePanel::merge);
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item, int column) {
        if (column >= kMine) choose(item, column == tree_->columnCount() - 1 ? kOwn : column - kSources);
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        while (item && !item->data(0, ToRole).isValid()) item = item->parent();
        if (item && item->parent()) resolve(item->data(0, FromRole).toLongLong());
    });
    // A comparison only holds for what it was made from
    connect(&editor_, &Editor::changed, this, [this] { if (!merging_ && !plan_.items.empty()) forget(); });

    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel("All made from"));
    top->addWidget(base_name_, 1);
    top->addWidget(choose_base);
    top->addWidget(base_text_button_);
    top->addWidget(no_base);
    auto* side = new QVBoxLayout;
    side->addWidget(add);
    auto* places = new QHBoxLayout;
    places->addWidget(up_);
    places->addWidget(down_);
    side->addLayout(places);
    for (auto* b : {text_, remove_, compare_}) side->addWidget(b);
    auto* middle = new QHBoxLayout;
    middle->addWidget(list_, 1);
    middle->addLayout(side);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(only_conflicts_);
    bottom->addStretch();
    bottom->addWidget(renumber_);
    bottom->addWidget(save_files_);
    bottom->addWidget(order_);
    bottom->addWidget(resolve_);
    bottom->addWidget(with_files_);
    bottom->addWidget(merge_);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addLayout(middle);
    layout->addWidget(about_);
    layout->addWidget(tree_, 1);
    layout->addLayout(bottom);
    show_files();
    forget();
}

void MergePanel::reload() {
    start_over();
}

void MergePanel::start_over() {
    numbers_.clear();
    forget();
    decided_.clear();
}

static QString name_of(const MergeItem& i) {
    QString out = QString("%1\x1f%2\x1f%3").arg(QString::fromStdString(i.table)).arg(static_cast<int>(i.kind)).arg(QString::fromStdString(i.column));
    for (const auto& [column, value] : i.key) out += QChar(0x1f) + shown(value);
    return out;
}

void MergePanel::remember() {
    for (const MergeItem& i : plan_.items)
        if (i.decided && !i.by_order) decided_[name_of(i)] = i.choice < 0 ? std::nullopt : std::optional(i.options[static_cast<size_t>(i.choice)]);
}

void MergePanel::recall() {
    if (decided_.empty()) return;
    for (MergeItem& i : plan_.items) {
        const auto it = decided_.find(name_of(i));
        if (it == decided_.end()) continue;
        if (!it->second) {
            i.choice = -1;
            i.decided = true;
            continue;
        }
        const MergeOption& was = *it->second;
        auto equal = [&](const MergeOption& o) {
            return same_value(o.value, was.value) && o.row.size() == was.row.size() &&
                   std::equal(o.row.begin(), o.row.end(), was.row.begin(), [](const auto& a, const auto& b) { return a.first == b.first && same_value(a.second, b.second); });
        };
        const auto o = std::find_if(i.options.begin(), i.options.end(), equal);
        if (o == i.options.end() && was.from != std::vector<int>{kOwn}) continue;  // that version is another one now
        i.choice = static_cast<int>(o - i.options.begin());
        if (o == i.options.end()) i.options.push_back(was);
        i.decided = true;
    }
}

void MergePanel::forget() {
    remember();
    plan_ = {};
    tree_->clear();
    about_->setText("Add the databases or packages whose changes should go into the open database.");
    renumber_->hide();
    save_files_->setVisible(!numbers_.empty() && !sources_.empty());
    resolve_->hide();
    order_->hide();
    with_files_->hide();
    merge_->hide();
    only_conflicts_->hide();
    compare_->setEnabled(db_.is_open() && !sources_.empty());
    remove_->setEnabled(!sources_.empty());
    up_->setEnabled(sources_.size() > 1);
    down_->setEnabled(sources_.size() > 1);
    text_->setEnabled(!sources_.empty());
    base_text_button_->setEnabled(!base_.empty());
}

std::string MergePanel::as_sqlite(const QString& path) {
    if (!QFileInfo(path).isFile()) throw DbError("There is no file " + path.toStdString());
    if (!path.endsWith(".fdb", Qt::CaseInsensitive)) return path.toStdString();
    const std::string to = converted_.filePath(QString("%1.sqlite").arg(++files_)).toStdString();
    fdb_to_sqlite(path.toStdString(), to);
    return to;
}

bool MergePanel::set_base(const QString& path) {
    Busy busy;
    try {
        base_ = path.isEmpty() ? std::string() : as_sqlite(path);
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return false;
    }
    base_file_ = path;
    base_text_ = path.isEmpty() ? QString() : locale_beside(path);
    made_.assign(sources_.size(), std::nullopt);
    show_files();
    start_over();
    return true;
}

bool MergePanel::add_source(const QString& path) {
    Busy busy;
    try {
        if (db_.is_open() && QFileInfo(path) == QFileInfo(QString::fromStdString(db_.path()))) throw DbError("That is the open database.");
        std::optional<ModPackage> package;
        MergeSource source;
        if (path.endsWith(".cdpackage", Qt::CaseInsensitive)) {
            package = read_package_file(path);
            if (package->name.isEmpty()) package->name = QFileInfo(path).completeBaseName();
            source.name = package->name;
        } else {
            source = {QFileInfo(path).fileName(), as_sqlite(path), locale_beside(path)};
        }
        // Two files of one name: with their folders
        for (const MergeSource& s : sources_)
            if (s.name == source.name) source.name = QFileInfo(path).dir().dirName() + "/" + source.name;
        sources_.push_back(std::move(source));
        packages_.push_back(std::move(package));
        made_.emplace_back();
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return false;
    }
    list_->addItem(path);
    list_->setCurrentRow(list_->count() - 1);
    list_->item(list_->count() - 1)->setData(Qt::UserRole, path);
    show_files();
    start_over();
    return true;
}

bool MergePanel::only_packages() const {
    return !packages_.empty() && std::all_of(packages_.begin(), packages_.end(), [](const auto& p) { return p.has_value(); });
}

bool MergePanel::with_packages() const {
    return std::any_of(packages_.begin(), packages_.end(), [](const auto& p) { return p.has_value(); });
}

void MergePanel::move(int source, int by) {
    const int to = source + by;
    if (source < 0 || to < 0 || source >= list_->count() || to >= list_->count()) return;
    std::swap(sources_[static_cast<size_t>(source)], sources_[static_cast<size_t>(to)]);
    std::swap(packages_[static_cast<size_t>(source)], packages_[static_cast<size_t>(to)]);
    std::swap(made_[static_cast<size_t>(source)], made_[static_cast<size_t>(to)]);
    list_->insertItem(to, list_->takeItem(source));
    list_->setCurrentRow(to);
    show_files();
    numbers_.clear();  // the first one keeps its numbers. What was decided by hand still holds
    forget();
}

void MergePanel::set_text(int source, const QString& path) {
    if (source < 0) made_.assign(sources_.size(), std::nullopt);
    else made_.at(static_cast<size_t>(source)).reset();
    (source < 0 ? base_text_ : sources_.at(static_cast<size_t>(source)).text) = path;
    show_files();
    forget();
}

void MergePanel::show_files() {
    auto with = [](const QString& file, const QString& text) { return file + (text.isEmpty() ? QString("   (no game text found)") : "   with " + text); };
    base_name_->setPlaceholderText(with_packages() && !only_packages() ? "needed for the databases in the list, not for the packages" : only_packages() ? "not needed: packages know what they were made from"
                                                   : "not known: every difference then counts as a change, and no row as removed");
    base_name_->setText(base_file_.isEmpty() ? QString() : with(base_file_, base_text_));
    for (int i = 0; i < list_->count(); ++i)
        if (const auto& p = packages_[static_cast<size_t>(i)]) {
            list_->item(i)->setText(QString("Package %1 %2%3: %4, %5").arg(p->name, p->version, p->author.isEmpty() ? "" : " by " + p->author, counted(p->rows.size(), "row", "rows"), counted(p->texts.size(), "text", "texts")) +
                                    (p->files.empty() ? QString() : QString(", %1 for the client").arg(counted(p->files.size(), "file", "files"))));
            list_->item(i)->setToolTip(p->about);
        } else list_->item(i)->setText(with(list_->item(i)->data(Qt::UserRole).toString(), sources_[static_cast<size_t>(i)].text));
}

bool MergePanel::compare() {
    if (!db_.is_open() || sources_.empty()) return false;
    Busy busy;
    remember();
    try {
        if (with_packages()) {
            // A database is a package as well, once it is known what it was made from
            std::vector<ModPackage> packages;
            for (size_t i = 0; i < packages_.size(); ++i) {
                if (!packages_[i] && !made_[i]) {
                    if (base_.empty()) throw DbError("Packages know what they were made from, a whole database does not. Choose above what " + sources_[i].name.toStdString() + " was made from, usually the game's own database.");
                    made_[i] = make_package(base_, sources_[i].path, base_text_, sources_[i].text);
                }
                packages.push_back(packages_[i] ? *packages_[i] : *made_[i]);
                packages.back().name = sources_[i].name;
            }
            unpacked_ = std::make_unique<QTemporaryDir>();
            replaced_.clear();
            without_.reset();
            const auto merged = db_mods(db_);
            for (size_t i = 0; i < packages_.size(); ++i)
                for (const DbMod& m : merged)
                    if (packages_[i] && m.package.name == packages_[i]->name) {
                        replaced_.push_back(m.package.name);
                        // Its things keep the numbers they have here
                        const int source = static_cast<int>(i);
                        for (const auto& [table, map] : m.numbers) for (const auto& [from, to] : map) numbers_.try_emplace({source, table, from}, to);
                        // One of those can now be the number of something new in the package
                        for (const auto& [table, all] : packages_[i]->new_numbers) {
                            std::set<qlonglong> used = all;
                            for (const auto& [key, to] : numbers_) if (std::get<1>(key) == table) used.insert(to);
                            for (const auto& [t, column] : numbered_things()) if (t == table) used.merge(numbers_of(db_, t, column));
                            const Numbers now(numbers_, source);
                            const auto mapped = now.all().find(table);
                            if (mapped == now.all().end()) continue;
                            for (const auto& [from, to] : mapped->second)
                                if (all.contains(to) && !now.has(table, to)) numbers_[{source, table, to}] = *used.insert(*used.rbegin() + 1).first;
                        }
                    }
            const LocaleFile* text = &names_.locale();
            if (!replaced_.empty()) {
                const std::string copy = unpacked_->filePath("without.sqlite").toStdString();
                db_.copy_to(copy);
                without_ = std::make_unique<DbManager>();
                without_->open(copy, false);
                text_without_ = names_.locale();
                Batch batch(*without_, text_without_.is_loaded() ? &text_without_ : nullptr);
                without_->begin();
                for (const QString& name : replaced_) take_out(batch, name);
                without_->commit();
                text = &text_without_;
            }
            DbManager& mine = without_ ? *without_ : db_;
            const Unpacked u = unpack(mine, text, packages, unpacked_->path());
            compared_ = u.sources;
            plan_ = plan_merge(mine, u.base, compared_, numbers_, text, u.base_text, &u.touched);
            plan_.notes = u.notes + plan_.notes;
            for (const DbMod& m : merged)
                if (std::find(replaced_.begin(), replaced_.end(), m.package.name) != replaced_.end())
                    plan_.notes << QString("%1 %2 is in the database already and gives way to this one. The open database is shown here without it.").arg(m.package.name, m.package.version);
            for (size_t i = 0; i < packages_.size(); ++i)
                if (packages_[i] && !packages_[i]->refused.isEmpty()) plan_.notes << QString("%1 has files that do not go into a client: %2").arg(sources_[i].name, packages_[i]->refused.mid(0, 4).join("; ") + (packages_[i]->refused.size() > 4 ? "; …" : ""));
        } else {
            compared_ = sources_;
            replaced_.clear();
            without_.reset();
            plan_ = plan_merge(db_, base_, compared_, numbers_, &names_.locale(), base_text_);
        }
    } catch (const DbError& e) {
        forget();
        about_->setText(QString::fromUtf8(e.what()));
        return false;
    }
    recall();
    show_plan();
    return true;
}

void MergePanel::show_plan() {
    tree_->clear();
    QStringList headers{"Where", "Made from", "Open database"};
    for (const MergeSource& s : sources_) headers << s.name;
    headers << "Your own";
    tree_->setColumnCount(static_cast<int>(headers.size()));
    tree_->setHeaderLabels(headers);
    tree_->setColumnHidden(kBase, base_.empty() && !with_packages());
    tree_->setColumnWidth(kWhere, 380);
    for (int c = 1; c < headers.size(); ++c) tree_->setColumnWidth(c, 190);

    size_t conflicts = 0;
    const bool only = only_conflicts_->isChecked();
    const auto& items = plan_.items;
    for (const MergeItem& i : items) conflicts += i.conflict;
    // Names of objects that are only in the sources, and whose each component is
    std::map<qlonglong, QString> added;
    for (const MergeItem& i : items)
        if (i.table == "Objects" && i.kind == MergeItem::Kind::Add)
            for (const char* column : {"name", "displayName"})
                for (const auto& [n, value] : i.options.front().row)
                    if (n == column && !value.toString().isEmpty()) added[i.key.front().second.toLongLong()] = value.toString();
    auto object = [&](qlonglong lot) {
        const QString name = names_.name("Objects", lot);
        const auto it = added.find(lot);
        return !name.isEmpty() ? name : it != added.end() ? it->second : QString();
    };
    std::map<std::pair<std::string, qlonglong>, std::set<qlonglong>> users;
    std::map<int, const ComponentType*> types;
    for (const ComponentType& c : component_types())
        if (*c.table) types[c.type] = &c;
    auto uses = [&](qlonglong lot, int type, qlonglong id) {
        if (const auto it = types.find(type); it != types.end() && id > 0) users[{it->second->table, id}].insert(lot);
    };
    if (!items.empty() && db_.has_table("ComponentsRegistry"))
        db_.query("SELECT id, component_type, component_id FROM ComponentsRegistry;", [&](sqlite3_stmt* s) { uses(sqlite3_column_int64(s, 0), sqlite3_column_int(s, 1), sqlite3_column_int64(s, 2)); });
    for (const MergeItem& i : items)
        if (i.table == "ComponentsRegistry" && i.kind == MergeItem::Kind::Add)
            for (const MergeOption& o : i.options)
                for (const auto& [n, value] : o.row)
                    if (n == "component_id") uses(i.key[0].second.toLongLong(), i.key.back().second.toInt(), value.toLongLong());
    std::vector<QTreeWidgetItem*> tables;
    for (size_t from = 0; from < items.size();) {
        const std::string& name = items[from].table;
        size_t to = from, rows = 0, hidden = 0;
        int in_conflict = 0;
        auto* table = new QTreeWidgetItem;
        table->setData(0, FromRole, static_cast<qulonglong>(from));
        while (to < items.size() && items[to].table == name) {
            const size_t first = to;
            bool conflict = false;
            for (; to < items.size() && items[to].table == name && items[to].key == items[first].key; ++to) conflict |= items[to].conflict;
            ++rows;
            in_conflict += conflict;
            if (only && !conflict) continue;
            if (static_cast<size_t>(table->childCount()) >= kShown) {
                ++hidden;
                continue;
            }
            const RowValues& key = items[first].key;
            QString title, called;
            for (size_t i = 0; i < key.size() && i < 4; ++i) {
                title += (i ? ", " : "") + QString("%1 %2").arg(QString::fromStdString(key[i].first), shown(key[i].second));
                if (called.isEmpty()) called = i ? names_.meaning(name, key[i].first, key[i].second) : names_.name(name, key[i].second.toLongLong());
                if (called.isEmpty() && !i) called = names_.meaning(name, key[i].first, key[i].second);
                const Relation* r = relation_of(name, key[i].first);
                const bool is_object = (!i && name == "Objects") || (r && std::string(r->parent) == "Objects");
                if (is_object && (called.isEmpty() || called.endsWith("not there"))) called = object(key[i].second.toLongLong());
            }
            if (const auto it = users.find({name, key.front().second.toLongLong()}); it != users.end()) {
                const qlonglong lot = *it->second.begin();
                called += QString(called.isEmpty() ? "" : "  ") + QString("of %1 %2").arg(lot).arg(object(lot));
                if (it->second.size() > 1) called += QString(" and %1 more").arg(it->second.size() - 1);
            }
            auto* row = new QTreeWidgetItem(table, {title + (called.isEmpty() ? "" : "  " + called)});
            row->setData(0, FromRole, static_cast<qulonglong>(first));
            row->setData(0, ToRole, static_cast<qulonglong>(to));
            for (size_t i = first; i < to; ++i) {
                const MergeItem& item = items[i];
                auto* leaf = item.kind == MergeItem::Kind::Edit || to - first > 1 ? new QTreeWidgetItem(row) : row;
                leaf->setData(0, FromRole, static_cast<qulonglong>(i));
                leaf->setData(0, ToRole, static_cast<qulonglong>(i + 1));
                leaf->setData(0, LeafRole, true);
                if (item.kind == MergeItem::Kind::Edit) {
                    auto cell = [&](const QVariant& v) { return !v.isValid() && name == kGameText ? QString("no text") : shown(v); };
                    leaf->setText(kWhere, QString::fromStdString(item.column));
                    leaf->setText(kBase, item.has_base ? cell(item.base) : name == kGameText ? QString("not known") : QString("no such row"));
                    leaf->setText(kMine, cell(item.mine));
                    for (const MergeOption& o : item.options)
                        for (int s : o.from) if (s >= 0) leaf->setText(kSources + s, cell(o.value));
                } else {
                    if (leaf != row) leaf->setText(kWhere, "the row");
                    leaf->setText(kBase, item.has_base ? "there" : "not there");
                    leaf->setText(kMine, item.has_mine ? "there" : "not there");
                    for (const MergeOption& o : item.options) {
                        for (int s : o.from) if (s >= 0) leaf->setText(kSources + s, item.kind == MergeItem::Kind::Add ? "new" : "removed");
                    }
                    if (item.kind == MergeItem::Kind::Add && !item.options.empty())
                        for (size_t c = 0; c < item.options.front().row.size(); ++c) {
                            const std::string& column = item.options.front().row[c].first;
                            auto* cell = new QTreeWidgetItem(leaf, {QString::fromStdString(column)});
                            bool any = false;
                            for (const MergeOption& o : item.options)
                                for (const auto& [n, value] : o.row)
                                    if (n == column)
                                        for (int s : o.from) {
                                            if (s < 0) continue;
                                            cell->setText(kSources + s, shown(value));
                                            any |= value.isValid();
                                        }
                            if (!any) delete cell;
                        }
                }
                leaf->setData(0, NameRole, leaf->text(kWhere));
                for (int c = kBase; c < tree_->columnCount(); ++c) leaf->setToolTip(c, leaf->text(c));
            }
            if (row->childCount() && row->data(0, LeafRole).toBool() == false) row->setExpanded(true);
        }
        table->setData(0, ToRole, static_cast<qulonglong>(to));
        table->setText(0, name == kGameText ? "Game text: " + counted(rows, "text", "texts") : QString("%1: %2").arg(QString::fromStdString(name), counted(rows, "row", "rows")) + (in_conflict ? QString(", %1 with a conflict").arg(in_conflict) : ""));
        if (hidden) (new QTreeWidgetItem(table, {QString("… and %1 more rows. A click on the table's own line is for them too.").arg(hidden)}))->setDisabled(true);
        if (table->childCount()) tables.push_back(table);
        else delete table;
        from = to;
    }
    for (auto* t : tables) {
        tree_->addTopLevelItem(t);
        QFont bold = tree_->font();
        bold.setBold(true);
        t->setFont(0, bold);
        t->setExpanded(tables.size() < 8);
        for (int i = 0; i < t->childCount(); ++i)
            if (!t->child(i)->data(0, LeafRole).toBool()) t->child(i)->setExpanded(true);
    }

    QStringList about;
    if (items.empty()) about << "Nothing in them is new to the open database.";
    else about << QString("%1, %2 of them in conflict (⚠): there the open database stays as it is until you choose. Click a cell to take that version; "
                          "a click on the line of a row or a table is for everything in it. A double-click shows the row on its own, to mix versions or type a value. What is taken is marked.").arg(counted(items.size(), "change", "changes")).arg(conflicts);
    if (!plan_.clashes.empty()) {
        QStringList some;
        for (const NumberClash& c : plan_.clashes) {
            if (some.size() == 6) { some << "…"; break; }
            some << QString("%1 %2").arg(QString::fromStdString(c.table)).arg(c.number) + (c.can_change ? "" : " (the game itself uses it, so it stays)");
        }
        about << QString("%1 for different things in different databases: %2").arg(counted(plan_.clashes.size(), "new number stands", "new numbers stand"), some.join(", "));
    }
    if (!numbers_.empty()) {
        QStringList some;
        for (const auto& [key, to] : numbers_) {
            if (some.size() == 6) { some << "…"; break; }
            const auto& [source, table, number] = key;
            some << QString("%1 %2 is now %3").arg(QString::fromStdString(table)).arg(number).arg(to);
        }
        about << QString("%1 a new number: %2. The rows that refer to them and the game text have it too. So do the scripts and zones of packages when they are installed with the merge. In all other files it is still the old one: save them with the new numbers.").arg(counted(numbers_.size(), "thing got", "things got"), some.join(", "));
    }
    about << plan_.notes;
    about_->setText(about.join("\n"));
    const auto changeable = std::count_if(plan_.clashes.begin(), plan_.clashes.end(), [](const NumberClash& c) { return c.can_change; });
    renumber_->setVisible(changeable > 0);
    renumber_->setText("Give new numbers to " + counted(static_cast<qulonglong>(changeable), "thing", "things"));
    save_files_->setVisible(!numbers_.empty());
    resolve_->setVisible(conflicts > 0);
    only_conflicts_->setVisible(!items.empty());
    merge_->setVisible(!items.empty() || files_to_install() > 0);
    mark();
}

void MergePanel::mark() {
    const QBrush taken = palette().brush(QPalette::Highlight), on_taken = palette().brush(QPalette::HighlightedText);
    bool own_there = false;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
        if (!(*it)->data(0, LeafRole).toBool()) continue;
        const MergeItem& item = plan_.items[(*it)->data(0, FromRole).toULongLong()];
        const int last = tree_->columnCount() - 1;
        if (item.conflict) (*it)->setText(kWhere, (item.decided ? "✓ " : "⚠ ") + (*it)->data(0, NameRole).toString());
        const MergeOption* own = own_option(item);
        own_there |= own != nullptr;
        const bool is_row = item.kind != MergeItem::Kind::Edit;
        (*it)->setText(last, !own ? QString() : is_row ? QString("new") : !own->value.isValid() && item.table == kGameText ? QString("no text") : shown(own->value));
        (*it)->setToolTip(last, (*it)->text(last));
        for (int c = 0; is_row && c < (*it)->childCount(); ++c) {
            QTreeWidgetItem* cell = (*it)->child(c);
            cell->setText(last, {});
            if (own)
                for (const auto& [name, value] : own->row)
                    if (cell->text(kWhere) == QString::fromStdString(name)) cell->setText(last, shown(value));
        }
        for (int c = kMine; c <= last; ++c) {
            bool on = item.choice < 0 && c == kMine;
            if (item.choice >= 0 && c >= kSources) {
                const auto& from = item.options[static_cast<size_t>(item.choice)].from;
                on = std::find(from.begin(), from.end(), c == last ? kOwn : c - kSources) != from.end();
            }
            (*it)->setBackground(c, on ? taken : QBrush());
            (*it)->setForeground(c, on ? on_taken : QBrush());
        }
    }
    tree_->setColumnHidden(tree_->columnCount() - 1, !own_there);
    const auto left = std::count_if(plan_.items.begin(), plan_.items.end(), [](const MergeItem& i) { return i.conflict && !i.decided; });
    resolve_->setText(left ? QString("Resolve conflicts… (%1 left)").arg(left) : QString("Look at the conflicts again…"));
    const auto chosen = std::count_if(plan_.items.begin(), plan_.items.end(), [](const MergeItem& i) { return i.choice >= 0; });
    order_->setVisible(left > 0);
    order_->setText("Let the order decide");
    const size_t files = files_to_install();
    with_files_->setVisible(files > 0);
    with_files_->setText(QString("Install their %1 too").arg(counted(files, "file", "files")));
    with_files_->setToolTip("Into the unpacked client, in the order of the list. What they replace is kept; the Mods tab takes them out again.");
    const bool install = files > 0 && with_files_->isChecked();
    merge_->setText(chosen ? "Merge " + counted(static_cast<qulonglong>(chosen), "change", "changes") : install ? QString("Install the files") : QString("Merge 0 changes"));
    merge_->setEnabled(chosen > 0 || install);
}

void MergePanel::choose(QTreeWidgetItem* item, int source) {
    while (item && !item->data(0, ToRole).isValid()) item = item->parent();  // a column of a new row
    if (!item) return;
    for (size_t i = item->data(0, FromRole).toULongLong(); i < item->data(0, ToRole).toULongLong(); ++i) {
        MergeItem& change = plan_.items[i];
        if (source == -1) change.choice = -1;
        bool found = source == -1;
        for (size_t o = 0; o < change.options.size(); ++o)
            if (std::find(change.options[o].from.begin(), change.options[o].from.end(), source) != change.options[o].from.end()) {
                change.choice = static_cast<int>(o);
                found = true;
            }
        if (found) {
            change.decided = true;
            change.by_order = false;
        }
    }
    mark();
}

void MergePanel::resolve(qsizetype item) {
    if (plan_.items.empty()) return;
    QStringList names;
    for (const MergeSource& s : sources_) names << s.name;
    ResolveDialog dialog(db_, names_, plan_, names, !base_.empty() || with_packages(), item, this);
    std::map<size_t, QString> titles;
    for (int t = 0; t < tree_->topLevelItemCount(); ++t)
        for (int r = 0; r < tree_->topLevelItem(t)->childCount(); ++r)
            if (const auto* row = tree_->topLevelItem(t)->child(r); row->data(0, FromRole).isValid())
                titles[row->data(0, FromRole).toULongLong()] = row->data(0, LeafRole).toBool() ? row->data(0, NameRole).toString() : row->text(kWhere);
    dialog.set_titles(std::move(titles));
    dialog.exec();
    mark();
}

void MergePanel::decide_by_order() {
    resource_manager::decide_by_order(plan_);
    mark();
}

size_t MergePanel::files_to_install() const {
    if (res_folder(db_.path()).isEmpty()) return 0;
    size_t out = 0;
    for (const auto& p : packages_)
        if (p) out += p->files.size();
    return out;
}

void MergePanel::give_new_numbers() {
    try {
        Busy busy;
        numbers_ = new_numbers(without_ ? *without_ : db_, compared_, plan_.clashes, numbers_);
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return;
    }
    compare();
}

bool MergePanel::merge() {
    // Written before anything changes, so that a package that cannot be read stops it all
    std::vector<QString> install;
    QTemporaryDir renumbered_ones;
    if (with_files_->isChecked() && files_to_install() > 0) {
        try {
            Busy busy;
            for (size_t i = 0; i < packages_.size(); ++i) {
                if (!packages_[i] || packages_[i]->files.empty()) continue;
                const Numbers numbers(numbers_, static_cast<int>(i));
                QString path = list_->item(static_cast<int>(i))->data(Qt::UserRole).toString();
                if (!numbers.empty()) {
                    std::vector<NumberUse> uses;
                    write_renumbered(i, renumbered_ones.filePath(QString("%1.cdpackage").arg(i)), numbers, uses);
                    path = renumbered_ones.filePath(QString("%1.cdpackage").arg(i));
                }
                install.push_back(path);
            }
        } catch (const DbError& e) {
            emit editor_.failed(QString::fromUtf8(e.what()));
            return false;
        }
    }
    int rows = 0;
    TakenOut before;
    if (!replaced_.empty() || std::any_of(plan_.items.begin(), plan_.items.end(), [](const MergeItem& i) { return i.choice >= 0; })) {
        merging_ = true;
        std::vector<std::pair<ModPackage, Numbers>> mods;
        try {
            Busy busy;
            for (size_t i = 0; i < packages_.size(); ++i) {
                if (!packages_[i]) continue;
                const Numbers numbers(numbers_, static_cast<int>(i));
                mods.emplace_back(renumbered(*packages_[i], numbers, compared_[i].path), numbers);
            }
            if (!mods.empty()) prepare_mods(db_);
        } catch (const DbError& e) {
            merging_ = false;
            emit editor_.failed(QString::fromUtf8(e.what()));
            return false;
        }
        const bool done = editor_.run("Merge databases", [&](Batch& b) {
            for (const QString& name : replaced_) {
                const TakenOut t = take_out(b, name);
                before.kept << t.kept;
                before.rows += t.rows;
            }
            if (!mods.empty()) record_mods(b, mods);
            rows = apply_merge(b, plan_);
        });
        merging_ = false;
        if (!done) return false;
    }
    forget();
    about_->setText(QString("%1 changed. Undo takes it back as one step%2; Changes & Checks finds references that lead nowhere now.")
                        .arg(counted(static_cast<qulonglong>(rows), "row", "rows"), install.empty() ? "" : ", but not the installed files: the Mods tab takes those out") +
                    (before.kept.isEmpty() ? QString() : "\nChanged since the older version was merged, so left as it was: " + before.kept.mid(0, 8).join("; ") + (before.kept.size() > 8 ? "; …" : "")));
    emit status_message(QString("Merged: %1 rows changed.").arg(rows));
    for (const QString& path : install) emit install_files(path);
    return true;
}

void MergePanel::write_renumbered(size_t i, const QString& to, const Numbers& numbers, std::vector<NumberUse>& uses) const {
    QTemporaryDir parts;
    std::vector<std::pair<QString, QString>> files;
    if (!packages_[i]->files.empty()) {
        const ZipReader zip(list_->item(static_cast<int>(i))->data(Qt::UserRole).toString());
        for (const auto& f : packages_[i]->files) {
            files.emplace_back(f.name, parts.filePath(QString::number(files.size())));
            write_bytes(files.back().second, with_numbers(f.name, zip.read(f.name), numbers, uses));
        }
    }
    write_package_file(to, renumbered(*packages_[i], numbers, compared_[i].path), files);
}

bool MergePanel::save_files(const QString& folder) {
    std::vector<NumberUse> uses;
    QStringList saved, without;
    try {
        Busy busy;
        auto file_name = [](QString name) {
            for (QChar& c : name)
                if (QString("<>:\"/\\|?*").contains(c) || c < ' ') c = '_';
            return name;
        };
        const QStringList before = QDir(folder).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
        auto fresh = [&](const QString& name) {
            if (before.contains(name, Qt::CaseInsensitive) || saved.contains(name, Qt::CaseInsensitive)) throw DbError("There is a " + name.toStdString() + " in that folder already.");
            saved << name;
            return folder + "/" + name;
        };
        for (size_t i = 0; i < sources_.size(); ++i) {
            const Numbers numbers(numbers_, static_cast<int>(i));
            if (numbers.empty()) continue;
            const QString path = list_->item(static_cast<int>(i))->data(Qt::UserRole).toString(), name = file_name(sources_[i].name);
            const size_t first = uses.size();
            if (packages_[i]) {
                write_renumbered(i, fresh(name + " (new numbers).cdpackage"), numbers, uses);
            } else {
                const QString res = client_of(path);
                if (res.isEmpty() || res == client_of(QString::fromStdString(db_.path()))) {
                    without << sources_[i].name;
                    continue;
                }
                QString to;
                for (const char* below : {"/scripts", "/maps"})
                    for (QDirIterator it(res + below, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
                        const QString file = it.next();
                        if (!has_numbers(file)) continue;
                        QFile in(file);
                        if (!in.open(QIODevice::ReadOnly)) throw DbError("Could not read " + file.toStdString() + ": " + in.errorString().toStdString());
                        const QByteArray bytes = in.readAll();
                        const QString place = "res/" + QDir(res).relativeFilePath(file);
                        const QByteArray now = with_numbers(place, bytes, numbers, uses);
                        if (now == bytes) continue;
                        if (to.isEmpty()) to = fresh(name + " (new numbers)");
                        write_bytes(to + "/" + place, now);
                    }
            }
            for (size_t u = first; u < uses.size(); ++u) uses[u].file = sources_[i].name + ": " + uses[u].file;
        }
        QStringList changed, unsure;
        for (const NumberUse& u : uses) {
            const QString place = u.file + (u.where.isEmpty() ? "" : ", " + u.where);
            if (u.table.empty()) unsure << place + ": " + u.text;
            else (u.changed ? changed : unsure) << QString("%1: %2 %3 -> %4   %5").arg(place, QString::fromStdString(u.table)).arg(u.from).arg(u.to).arg(u.text);
        }
        QStringList report{"New numbers"};
        for (const auto& [key, to] : numbers_)
            report << QString("%1: %2 %3 -> %4").arg(sources_[static_cast<size_t>(std::get<0>(key))].name, QString::fromStdString(std::get<1>(key))).arg(std::get<2>(key)).arg(to);
        report << "" << QString("Changed (%1)").arg(changed.size()) << changed << "" << QString("Left as it was; it may mean one of these things (%1)").arg(unsure.size()) << unsure;
        if (!without.isEmpty()) report << "" << "No client of its own is known for: " + without.join(", ");
        write_bytes(fresh("new numbers.txt"), report.join("\n").toUtf8() + "\n");
        about_->setText(QString("Saved in %1: %2.\n%3 changed in the files, %4 left for you to look at; new numbers.txt lists them all.%5\nInstall the files of a saved package in the Mods tab.")
                            .arg(folder, saved.join(", "), counted(static_cast<qulonglong>(changed.size()), "place", "places"), counted(static_cast<qulonglong>(unsure.size()), "place is", "places are"),
                                 without.isEmpty() ? QString() : "\nNo client of its own is known for " + without.join(", ") + "."));
    } catch (const DbError& e) {
        emit editor_.failed(QString::fromUtf8(e.what()));
        return false;
    }
    return true;
}

} // namespace resource_manager
