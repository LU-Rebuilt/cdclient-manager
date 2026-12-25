// Tests for the database part. With a path to a CDClient SQLite file, also adds every relation
// of its diagram to a copy. With the client's res folder after it, paints minifigs too.
#include "columns.h"
#include "db_manager.h"
#include "schema_patcher.h"
#include "sysdiagrams_decoder.h"
#include "compare.h"
#include "fdb_files.h"
#include "server_migration.h"
#include "table_model.h"
#include "zone_files.h"
#include "checks.h"
#include "client_files.h"
#include "client_unpack.h"
#include "own_zone.h"
#include "publish_check.h"
#include "netdevil/archive/pk/pack_catalog.h"
#include "netdevil/archive/pk/pk_writer.h"
#include "netdevil/archive/pki/pki_writer.h"
#include "client_mods.h"
#include "dds_encoder.h"
#include "pictures.h"
#include "number_files.h"
#include "uses.h"
#include "zip_file.h"
#include "netdevil/common/ldf/ldf_reader.h"
#include "netdevil/zone/lvl/lvl_reader.h"
#include "netdevil/zone/lvl/lvl_writer.h"
#include "goods.h"
#include "item_sources.h"
#include "lists.h"
#include "mission_graph.h"
#include "panels/place_dialog.h"
#include "panels/bulk_dialog.h"
#include "panels/levels_panel.h"
#include "panels/lists_panel.h"
#include "panels/outline_view.h"
#include "panels/picture_dialog.h"
#include "panels/textures_view.h"
#include "panels/record_panel.h"
#include "panels/zone_view.h"
#include "panels/merge_panel.h"
#include "panels/mods_panel.h"
#include "panels/resolve_dialog.h"
#include "panels/review_panel.h"
#include "panels/scripts_panel.h"
#include "scripts.h"
#include "nif_gl_widget.h"
#include "panels/table_view_panel.h"

#include "loot/loot_panel.h"
#include "loot/object_loot_panel.h"
#include "loot/simulator_panel.h"
#include "loot/vendor_panel.h"

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace resource_manager;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static QVariant one(DbManager& db, const std::string& sql) {
    QVariant v;
    db.query(sql, [&](sqlite3_stmt* s) {
        if (sqlite3_column_type(s, 0) != SQLITE_NULL)
            v = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s, 0)));
    });
    return v;
}

static void test_table_edits() {
    DbManager db;
    db.open(":memory:");
    db.exec("CREATE TABLE \"T\" ([id] INT32, [life] INT32, [scale] REAL, [name] TEXT4);"
            "INSERT INTO T VALUES (1, NULL, 0.30000001192092896, 'it''s'), (1, NULL, 0.30000001192092896, 'it''s');");
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    TableModel model(editor, names);
    QString error;
    QObject::connect(&model, &TableModel::edit_error, [&](const QString& m) { error = m; });
    QObject::connect(&editor, &Editor::failed, [&](const QString& m) { error = m; });
    model.load("T");
    CHECK(model.rowCount() == 2);
    CHECK(model.data(model.index(0, 1)).toString() == "NULL");
    CHECK(model.data(model.index(0, 1), Qt::EditRole).toString().isEmpty());
    CHECK(model.data(model.index(0, 2)).toString() == "0.3");

    // Leaving a cell as it was writes nothing.
    CHECK(model.setData(model.index(0, 1), ""));
    CHECK(model.setData(model.index(0, 2), "0.3"));
    CHECK(undo.count() == 0);

    // Only this row, though its twin has the same values and a NULL.
    CHECK(model.setData(model.index(0, 1), "25"));
    CHECK(one(db, "SELECT life FROM T WHERE rowid=1") == "25");
    CHECK(!one(db, "SELECT life FROM T WHERE rowid=2").isValid());
    CHECK(one(db, "SELECT typeof(life) FROM T WHERE rowid=1") == "integer");
    CHECK(model.setData(model.index(0, 1), ""));
    CHECK(!one(db, "SELECT life FROM T WHERE rowid=1").isValid());
    undo.undo();
    CHECK(one(db, "SELECT life FROM T WHERE rowid=1") == "25");
    undo.undo();
    CHECK(!one(db, "SELECT life FROM T WHERE rowid=1").isValid());
    CHECK(model.data(model.index(0, 1)).toString() == "NULL");
    undo.redo();
    CHECK(one(db, "SELECT life FROM T WHERE rowid=1") == "25");

    // Undo also works after the rows shown have changed.
    model.load("T", "rowid = 2");
    undo.undo();
    CHECK(!one(db, "SELECT life FROM T WHERE rowid=1").isValid());
    model.load("T");

    CHECK(!model.setData(model.index(0, 1), "abc"));
    CHECK(error.contains("whole number"));
    CHECK(!model.setData(model.index(0, 1), "5000000000"));
    CHECK(!model.setData(model.index(0, 2), "1e300"));
    CHECK(!model.setData(model.index(0, 2), "nan"));
    CHECK(!model.setData(model.index(0, 2), "inf"));
    CHECK(!one(db, "SELECT life FROM T WHERE rowid=1").isValid());

    CHECK(model.setData(model.index(1, 3), ""));
    CHECK(one(db, "SELECT name FROM T WHERE rowid=2") == "");
    CHECK(model.set_null(model.index(1, 3)));
    CHECK(!one(db, "SELECT name FROM T WHERE rowid=2").isValid());

    db.exec("DELETE FROM T WHERE rowid=1;");
    error.clear();
    CHECK(!model.setData(model.index(0, 1), "3"));
    CHECK(error.contains("no longer"));
}

static void test_open() {
    QTemporaryDir dir;
    QFile junk(dir.filePath("junk.sqlite"));
    CHECK(junk.open(QIODevice::WriteOnly));
    junk.write(QByteArray(5000, 'x'));
    junk.close();
    DbManager db;
    db.open(":memory:");
    db.exec("CREATE TABLE T (b INT_BOOL, l INT64);");
    try { db.open(junk.fileName().toStdString()); CHECK(false); } catch (const DbError&) {}
    CHECK(db.has_table("T"));
    const auto columns = db.columns("T");
    auto refused = [&](size_t column, const char* text) {
        try { DbManager::from_text(columns[column], text); return false; } catch (const DbError&) { return true; }
    };
    CHECK(refused(0, "7") && !refused(0, "1") && !refused(1, "5000000000"));
}

static void test_rows() {
    DbManager db;
    db.open(":memory:");
    db.exec("CREATE TABLE T (id INT32, x TEXT4, b BLOB_NONE); INSERT INTO T VALUES (3,'c',NULL),(1,'a',x'0001'),(NULL,'b',NULL),(1,'a',x'0001');");
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    TableViewPanel panel(editor, names);
    panel.load_table("T");
    auto all = [&] { return one(db, "SELECT group_concat(rowid||':'||coalesce(id,'-')||coalesce(x,'-')||hex(b)) FROM (SELECT rowid,* FROM T ORDER BY rowid)"); };
    const QVariant before = all();
    TableModel* m = panel.model();
    m->sort(0, Qt::AscendingOrder);
    CHECK(m->rowid(0) == 3);  // NULL first
    CHECK(m->rowid(3) == 1);

    panel.view()->selectRow(m->row_of(2));
    panel.duplicate_rows();
    CHECK(m->rowCount() == 5);
    CHECK(one(db, "SELECT count(*) FROM T WHERE id=1 AND x='a' AND b=x'0001'") == "3");
    panel.view()->selectRow(m->row_of(2));
    panel.delete_rows();
    panel.add_row();
    CHECK(m->rowCount() == 5);
    CHECK(!editor.run("half", [](Batch& b) { b.set("T", 1, "x", "gone"); b.set("T", 99, "x", "no such row"); }));
    CHECK(one(db, "SELECT x FROM T WHERE rowid=1") == "c");
    while (undo.canUndo()) undo.undo();
    CHECK(all() == before);
    CHECK(m->rowCount() == 4);
    while (undo.canRedo()) undo.redo();
    CHECK(m->rowCount() == 5);
    while (undo.canUndo()) undo.undo();
    CHECK(all() == before);
}

static void test_compare() {
    QTemporaryDir dir;
    const std::string before = dir.filePath("before.sqlite").toStdString(), after = dir.filePath("after.sqlite").toStdString();
    DbManager db;
    db.open(after);
    db.exec("CREATE TABLE K (id INT32, x TEXT4, r REAL); INSERT INTO K VALUES (1,'it''s',0.5),(2,'b',NULL),(3,'c',1);"
            "CREATE TABLE M (id INT32, v INT32); INSERT INTO M VALUES (1,1),(1,1),(1,2),(2,NULL);");
    db.copy_to(before);
    CHECK(compare(db, before).empty());
    db.exec("UPDATE K SET x='new; it''s', r=0.1 WHERE id=1; DELETE FROM K WHERE id=2; INSERT INTO K VALUES (4,NULL,2);"
            "DELETE FROM M WHERE rowid=1; UPDATE M SET v=7 WHERE id=2;");
    const auto diffs = compare(db, before);
    CHECK(diffs.size() == 2);
    CHECK(diffs[0].table == "K" && diffs[0].key == "id");
    CHECK(diffs[0].edited.size() == 1 && diffs[0].edited[0].cells.size() == 2);
    CHECK(diffs[0].added.size() == 1 && diffs[0].removed.size() == 1);
    CHECK(diffs[1].key.empty() && diffs[1].added.size() == 1 && diffs[1].removed.size() == 2);
    {
        DbManager old;
        old.open(before);
        old.exec(diff_sql(diffs));
    }
    CHECK(compare(db, before).empty());
}

static void test_merge() {
    QTemporaryDir dir;
    auto file = [&](const char* name) { return dir.filePath(name).toStdString(); };
    const std::string base = file("base.sqlite"), a = file("a.sqlite"), b = file("b.sqlite"), open = file("open.sqlite");
    {
        DbManager db;
        db.open(base);
        db.exec("CREATE TABLE Objects (id INT32, name TEXT4, type TEXT4);"
                "INSERT INTO Objects VALUES (1,'one','t'),(2,'two','t'),(3,'three','t'),(4,'four','t');"
                "CREATE TABLE ComponentsRegistry (id INT32, component_type INT32, component_id INT32);"
                "INSERT INTO ComponentsRegistry VALUES (1,2,10),(1,11,5);"
                "CREATE TABLE RenderComponent (id INT32, render_asset TEXT4); INSERT INTO RenderComponent VALUES (10,'x.nif');"
                "CREATE TABLE ItemSets (setID INT32, itemIDs TEXT4); INSERT INTO ItemSets VALUES (1,'1,2');"
                "CREATE TABLE LootMatrix (LootMatrixIndex INT32, LootTableIndex INT32, percent REAL, id INT32); INSERT INTO LootMatrix VALUES (1,1,0.1,1);");
        for (const std::string& to : {a, b, open}) db.copy_to(to);
    }
    auto run = [](const std::string& path, const char* sql) { DbManager db; db.open(path); db.exec(sql); };
    // Both edit object 2 in different columns, and object 3 in the same one; a removes object 4.
    // Both make an object 5 with a model 11, and a line of loot with the number 2.
    run(a, "UPDATE Objects SET name='two a' WHERE id=2; UPDATE Objects SET name='three a' WHERE id=3; DELETE FROM Objects WHERE id=4;"
           "INSERT INTO Objects VALUES (5,'five a','t'); INSERT INTO ComponentsRegistry VALUES (5,2,11); INSERT INTO RenderComponent VALUES (11,'a.nif');"
           "INSERT INTO LootMatrix VALUES (1,2,0.5,2);");
    run(b, "UPDATE Objects SET type='b' WHERE id=2; UPDATE Objects SET name='three b' WHERE id=3;"
           "INSERT INTO Objects VALUES (5,'five b','t'); INSERT INTO ComponentsRegistry VALUES (5,2,11); INSERT INTO RenderComponent VALUES (11,'b.nif');"
           "INSERT INTO ItemSets VALUES (2,'5, 1,55'); INSERT INTO LootMatrix VALUES (1,3,0.25,2);");
    run(open, "UPDATE Objects SET type='mine' WHERE id=1;");
    DbManager db;
    db.open(open);
    const std::vector<MergeSource> sources{{"a", a}, {"b", b}};
    auto item = [](const MergePlan& plan, const char* table, qlonglong key, MergeItem::Kind kind, const char* column = "") {
        for (const MergeItem& i : plan.items)
            if (i.table == table && i.key.front().second.toLongLong() == key && i.kind == kind && i.column == column) return &i;
        return static_cast<const MergeItem*>(nullptr);
    };
    using Kind = MergeItem::Kind;
    MergePlan plan = plan_merge(db, base, sources);
    const MergeItem *name = item(plan, "Objects", 2, Kind::Edit, "name"), *type = item(plan, "Objects", 2, Kind::Edit, "type"), *both = item(plan, "Objects", 3, Kind::Edit, "name");
    CHECK(name && !name->conflict && name->choice == 0 && type && !type->conflict);
    CHECK(both && both->conflict && both->choice == -1 && both->options.size() == 2);
    const MergeItem *gone = item(plan, "Objects", 4, Kind::Remove), *five = item(plan, "Objects", 5, Kind::Add);
    CHECK(gone && !gone->conflict && five && five->conflict && five->options.size() == 2);
    CHECK(!item(plan, "Objects", 1, Kind::Edit, "type"));  // the open one's own change
    std::set<std::string> clashes;
    for (const NumberClash& c : plan.clashes) clashes.insert(c.table + std::to_string(c.number));
    CHECK((clashes == std::set<std::string>{"Objects5", "RenderComponent11"}));

    // A number of its own for each
    const NewNumbers numbers = new_numbers(db, sources, plan.clashes);
    CHECK(numbers.size() == 2 && numbers.at({1, "Objects", 5}) == 6 && numbers.at({1, "RenderComponent", 11}) == 12);
    plan = plan_merge(db, base, sources, numbers);
    CHECK(plan.clashes.empty());
    db.copy_to(file("before.sqlite"));
    QUndoStack undo;
    Editor editor(db, &undo);
    CHECK(editor.run("Merge", [&](Batch& batch) { apply_merge(batch, plan); }) && undo.count() == 1);
    auto text = [&](const std::string& sql) { return db.first(sql).toString(); };
    CHECK(text("SELECT name || type FROM Objects WHERE id=2;") == "two ab" && text("SELECT name FROM Objects WHERE id=3;") == "three");
    CHECK(text("SELECT name FROM Objects WHERE id=5;") == "five a" && text("SELECT name FROM Objects WHERE id=6;") == "five b");
    CHECK(text("SELECT r.render_asset FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id WHERE c.id=6;") == "b.nif");
    CHECK(text("SELECT r.render_asset FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id WHERE c.id=5;") == "a.nif");
    CHECK(text("SELECT itemIDs FROM ItemSets WHERE setID=2;") == "6, 1,55");
    CHECK(db.first("SELECT COUNT(*) FROM Objects WHERE id=4;").toInt() == 0 && text("SELECT type FROM Objects WHERE id=1;") == "mine");
    CHECK(db.first("SELECT COUNT(*) = 3 AND COUNT(DISTINCT id) = 3 FROM LootMatrix;").toBool());
    // What was taken is not offered again
    const MergePlan again = plan_merge(db, base, sources, numbers);
    CHECK(std::all_of(again.items.begin(), again.items.end(), [](const MergeItem& i) { return i.conflict; }));
    undo.undo();
    CHECK(compare(db, file("before.sqlite")).empty());

    // The game text goes with it
    {
        auto write = [&](const char* name, const QByteArray& phrases) {
            QDir().mkpath(QFileInfo(dir.filePath(name)).path());
            QFile out(dir.filePath(name));
            CHECK(out.open(QIODevice::WriteOnly));
            out.write("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<localization version=\"1.200000\">\n    <locales count=\"2\">\n        <locale>en_US</locale>\n"
                      "        <locale>de_DE</locale>\n    </locales>\n    <phrases count=\"3\">\n" + phrases + "    </phrases>\n</localization>\n");
        };
        auto phrase = [](const char* id, const char* en, const char* de) {
            QByteArray out = QByteArray("        <phrase id=\"") + id + "\">\n";
            if (en) out += QByteArray("            <translation locale=\"en_US\">") + en + "</translation>\n";
            if (de) out += QByteArray("            <translation locale=\"de_DE\">") + de + "</translation>\n";
            return out + "        </phrase>\n";
        };
        const QByteArray one = phrase("Objects_1_name", "One", "Eins"), ui = phrase("UI_OK", "OK", "OK");
        write("t/base.xml", one + ui + phrase("Objects_4_name", "Four", "Vier"));
        write("t/open.xml", one + ui + phrase("Objects_4_name", "Four", "Vier"));
        write("t/a.xml", phrase("Objects_1_name", "One a", "Eins") + ui + phrase("Objects_5_name", "Five a", nullptr));
        write("t/b.xml", phrase("Objects_1_name", "One b", "Eins b") + ui + phrase("Objects_4_name", "Four", "Vier") + phrase("Objects_5_name", "Five b", "F\xC3\xBCnf"));
        LocaleFile locale;
        locale.load(dir.filePath("t/open.xml"));
        const std::string was = locale.content();
        auto with_text = sources;
        with_text[0].text = dir.filePath("t/a.xml");
        with_text[1].text = dir.filePath("t/b.xml");
        MergePlan texts = plan_merge(db, base, with_text, numbers, &locale, dir.filePath("t/base.xml"));
        std::map<std::string, const MergeItem*> by;
        for (const MergeItem& i : texts.items)
            if (i.table == kGameText) by[i.key.front().second.toString().toStdString() + " " + i.column] = &i;
        CHECK(by.size() == 7 && by.contains("Objects_5_name en_US") && by.contains("Objects_6_name de_DE") && !by.contains("Objects_5_name de_DE"));
        CHECK(by["Objects_1_name en_US"]->conflict && !by["Objects_1_name de_DE"]->conflict && !by["Objects_4_name en_US"]->conflict);
        editor.set_locale(&locale);
        CHECK(editor.run("Merge", [&](Batch& batch) { apply_merge(batch, texts); }));
        CHECK(locale.text("Objects_1_name") == "One" && locale.text("Objects_1_name", "de_DE") == "Eins b" && locale.text("Objects_4_name").isNull());
        CHECK(locale.text("Objects_5_name") == "Five a" && locale.text("Objects_6_name") == "Five b" && locale.text("Objects_6_name", "de_DE") == QString::fromUtf8("F\xC3\xBCnf"));
        undo.undo();
        for (const char* id : {"Objects_1_name", "Objects_4_name", "UI_OK"}) CHECK(!locale.text(id).isNull());
        CHECK(locale.text("Objects_5_name").isNull() && locale.content().size() == was.size());
        // Without the one they were made from, nothing is taken out
        texts = plan_merge(db, "", {{"a", a, dir.filePath("t/a.xml")}}, {}, &locale);
        CHECK(std::none_of(texts.items.begin(), texts.items.end(), [](const MergeItem& i) { return i.table == kGameText && !i.options.front().value.isValid(); }));
        editor.set_locale(nullptr);
    }

    // Without the base nothing counts as removed
    plan = plan_merge(db, "", {{"a", a}});
    CHECK(plan.clashes.empty() && !item(plan, "Objects", 4, Kind::Remove) && item(plan, "Objects", 1, Kind::Edit, "type"));

    // The same through the window
    Names names(db);
    MergePanel panel(editor, names);
    CHECK(panel.set_base(QString::fromStdString(base)) && panel.add_source(QString::fromStdString(a)) && panel.add_source(QString::fromStdString(b)) && panel.compare());
    panel.give_new_numbers();
    CHECK(panel.plan().clashes.empty());
    {   // By hand: object 3 is the only conflict
        MergePlan by_hand = panel.plan();
        ResolveDialog dialog(db, names, by_hand, {"a", "b"}, true);
        QTableWidget* t = dialog.table();
        const int result = t->columnCount() - 1;
        CHECK(result == 4 && dialog.left() == 1 && t->rowCount() == 1 && t->item(0, 2)->text() == "three a" && t->item(0, 3)->text() == "three b" && t->item(0, result)->text() == "three");
        dialog.take(0, 3);
        CHECK(t->item(0, result)->text() == "three b" && dialog.left() == 0);
        CHECK(dialog.type(0, "three both") && t->item(0, result)->text() == "three both" && dialog.type(0, "three of us"));
        MergeItem* three = nullptr;
        for (MergeItem& i : by_hand.items)
            if (i.table == "Objects" && i.key.front().second.toLongLong() == 3) three = &i;
        CHECK(three && three->options.size() == 3 && own_option(*three) && three->choice == 2 && !dialog.type(0, QString::fromUtf8("\xE6\x97\xA5")) == db.is_1252());
        dialog.type(0, "three of us");
        CHECK(editor.run("Merge", [&](Batch& batch) { apply_merge(batch, by_hand); }) && text("SELECT name FROM Objects WHERE id=3;") == "three of us");
        undo.undo();
        CHECK(dialog.type(0, {}, true) && three->options[static_cast<size_t>(three->choice)].value.isNull());
        dialog.take(0, 1);
        CHECK(three->choice == -1 && !own_option(*three) && three->decided);
    }
    {   // A new row that both have, and a number column: a mix of the two
        MergePlan by_hand = plan_merge(db, base, sources);
        qsizetype five_at = -1;
        for (size_t i = 0; i < by_hand.items.size(); ++i)
            if (by_hand.items[i].table == "RenderComponent") five_at = static_cast<qsizetype>(i);
        ResolveDialog dialog(db, names, by_hand, {"a", "b"}, true, five_at);
        MergeItem& row = by_hand.items[static_cast<size_t>(five_at)];
        CHECK(dialog.table()->rowCount() == 3 && row.choice == -1 && !dialog.type(2, "c.nif"));  // not taken yet
        dialog.take(2, 3);
        CHECK(row.choice == 1 && dialog.type(2, "c.nif") && row.choice == 2 && row.options[2].row.back().second == "c.nif" && row.options[2].row.front().second == 11);
        CHECK(!dialog.type(1, "12"));  // its number
        dialog.take(2, 2);
        CHECK(row.choice == 0 && row.options.size() == 2);
        dialog.take_all(1);
        CHECK(row.choice == -1);
        MergeItem number;
        number.table = "Objects";
        number.column = "id";
        number.key = {{"id", 1}};
        number.mine = 1;
        number.conflict = true;
        number.options = {{2, {}, {0}}, {3, {}, {1}}};
        MergePlan one_number;
        one_number.items = {number};
        ResolveDialog numbers_only(db, names, one_number, {"a", "b"}, false);
        CHECK(!numbers_only.type(0, "x") && one_number.items[0].choice == -1 && numbers_only.type(0, "7") && one_number.items[0].options[2].value == 7);
    }
    // Decisions outlive another comparison. The merge above closed the one that was open.
    CHECK(panel.plan().items.empty() && panel.compare() && panel.plan().clashes.empty());
    for (int i = 0; i < panel.tree()->topLevelItemCount(); ++i) panel.choose(panel.tree()->topLevelItem(i), 1);
    CHECK(panel.compare());
    for (const MergeItem& i : panel.plan().items)
        if (i.table == "Objects" && i.key.front().second.toLongLong() == 3) CHECK(i.decided && i.choice == 1);
    CHECK(panel.merge() && text("SELECT name FROM Objects WHERE id=3;") == "three b" && text("SELECT name FROM Objects WHERE id=6;") == "five b");
    undo.undo();
    CHECK(compare(db, file("before.sqlite")).empty());
}

static void test_package() {
    QTemporaryDir dir;
    auto file = [&](const char* name) { return dir.filePath(name).toStdString(); };
    {
        DbManager db;
        db.open(file("base"));
        db.exec("CREATE TABLE Objects (id INT32, name TEXT4, scale REAL); INSERT INTO Objects VALUES (1,'one',0.1),(2,'two',1),(3,'three',NULL),(4,'',2);"
                "CREATE TABLE ComponentsRegistry (id INT32, component_type INT32, component_id INT32); INSERT INTO ComponentsRegistry VALUES (1,2,10);"
                "CREATE TABLE RenderComponent (id INT32, render_asset TEXT4); INSERT INTO RenderComponent VALUES (10,'x.nif');"
                "CREATE TABLE Extra (id INT32, v INT32); INSERT INTO Extra VALUES (1,1);");
        for (const char* to : {"mod", "open", "again"}) db.copy_to(file(to));
    }
    auto run = [](const std::string& path, const char* sql) { DbManager db; db.open(path); db.exec(sql); };
    run(file("mod"), "UPDATE Objects SET name='two m', scale=0.3 WHERE id=2; UPDATE Objects SET name=NULL WHERE id=4; DELETE FROM Objects WHERE id=3;"
                     "INSERT INTO Objects VALUES (5,'\"new\" m',0.7); INSERT INTO ComponentsRegistry VALUES (5,2,11); INSERT INTO RenderComponent VALUES (11,'m.nif'); UPDATE Extra SET v=2;");
    ModPackage package = make_package(file("base"), file("mod"), {}, {});
    package.name = "M";
    const QByteArray json = write_package(package);
    const ModPackage read = read_package(json);
    CHECK(write_package(read) == json && read.rows.size() == package.rows.size() && read.new_numbers.at("Objects") == std::set<qlonglong>{5});
    for (const char* bad : {"", "[]", "{}", "{\"format\":\"cdclient-package\",\"format_version\":2}",
                            "{\"format\":\"cdclient-package\",\"format_version\":1,\"tables\":{\"Objects\":[{\"change\":\"remove\",\"key\":{},\"row\":{\"id\":1}}]}}",
                            "{\"format\":\"cdclient-package\",\"format_version\":1,\"tables\":{\"Objects\":[{\"change\":\"edit\",\"key\":{\"id\":1},\"cells\":{\"name\":[1]}}]}}"}) {
        bool refused = false;
        try { read_package(bad); } catch (const DbError&) { refused = true; }
        CHECK(refused);
    }

    auto merge = [&](DbManager& db, Editor& editor, const char* folder, bool renumber) {
        QDir().mkpath(dir.filePath(folder));
        const Unpacked u = unpack(db, nullptr, {read}, dir.filePath(folder));
        MergePlan plan = plan_merge(db, u.base, u.sources);
        {   // Reading only what the package touches finds the same
            const MergePlan quick = plan_merge(db, u.base, u.sources, {}, nullptr, {}, &u.touched);
            CHECK(quick.items.size() == plan.items.size() && quick.clashes.size() == plan.clashes.size());
            for (size_t i = 0; i < std::min(quick.items.size(), plan.items.size()); ++i)
                CHECK(quick.items[i].table == plan.items[i].table && quick.items[i].key == plan.items[i].key && quick.items[i].column == plan.items[i].column && quick.items[i].choice == plan.items[i].choice);
        }
        if (renumber) plan = plan_merge(db, u.base, u.sources, new_numbers(db, u.sources, plan.clashes));
        CHECK(editor.run("Merge", [&](Batch& b) { apply_merge(b, plan); }));
        plan.notes << u.notes;
        return plan;
    };
    {   // Into what it was made from: the mod itself
        DbManager db;
        db.open(file("again"));
        QUndoStack undo;
        Editor editor(db, &undo);
        const MergePlan plan = merge(db, editor, "u1", false);
        CHECK(std::none_of(plan.items.begin(), plan.items.end(), [](const MergeItem& i) { return i.conflict; }) && compare(db, file("mod")).empty());
        const MergePlan twice = merge(db, editor, "u2", false);
        CHECK(twice.items.empty() && twice.clashes.empty());
    }
    // Into one with other changes: another object 5 with parts of its own, object 2 with another name, no object 4
    run(file("open"), "UPDATE Objects SET name='two o' WHERE id=2; DELETE FROM Objects WHERE id=4; DROP TABLE Extra;"
                      "INSERT INTO Objects VALUES (5,'other',1); INSERT INTO ComponentsRegistry VALUES (5,2,11),(5,11,3); INSERT INTO RenderComponent VALUES (11,'o.nif');");
    DbManager db;
    db.open(file("open"));
    db.copy_to(file("before"));
    QUndoStack undo;
    Editor editor(db, &undo);
    const MergePlan plan = merge(db, editor, "u3", true);
    CHECK(plan.notes.size() == 2);  // no Extra, no object 4
    auto text = [&](const char* sql) { return db.first(sql).toString(); };
    CHECK(text("SELECT name FROM Objects WHERE id=2;") == "two o" && std::abs(db.first("SELECT scale FROM Objects WHERE id=2;").toDouble() - 0.3) < 1e-6);
    CHECK(text("SELECT name FROM Objects WHERE id=5;") == "other" && text("SELECT name FROM Objects WHERE id=6;") == "\"new\" m");
    CHECK(text("SELECT group_concat(component_type || ':' || component_id) FROM (SELECT * FROM ComponentsRegistry WHERE id=5 ORDER BY component_type);") == "2:11,11:3");
    CHECK(text("SELECT group_concat(component_type || ':' || component_id) FROM ComponentsRegistry WHERE id=6;") == "2:12");
    CHECK(text("SELECT render_asset FROM RenderComponent WHERE id=12;") == "m.nif" && text("SELECT render_asset FROM RenderComponent WHERE id=11;") == "o.nif");
    CHECK(!db.first("SELECT id FROM Objects WHERE id=3;").isValid());
    undo.undo();
    CHECK(compare(db, file("before")).empty());

    // Through the window
    Names names(db);
    ReviewPanel review(editor, names);
    CHECK(review.save_package(package, dir.filePath("m.cdpackage")));
    MergePanel panel(editor, names);
    CHECK(panel.add_source(dir.filePath("m.cdpackage")) && panel.compare() && !panel.plan().clashes.empty());
    panel.give_new_numbers();
    CHECK(panel.plan().clashes.empty() && panel.merge() && text("SELECT name FROM Objects WHERE id=6;") == "\"new\" m");
}

// Two mods that made their skills with the same numbers, and every place that names a skill
static void test_skill_numbers() {
    QTemporaryDir dir;
    auto file = [&](const char* name) { return dir.filePath(name).toStdString(); };
    {
        DbManager db;
        db.open(file("base"));
        db.exec("CREATE TABLE SkillBehavior (skillID INT32, behaviorID INT32, oomSkillID TEXT4, cooldown REAL); INSERT INTO SkillBehavior VALUES (1,10,'',1),(34,10,'',1);"
                "CREATE TABLE BehaviorTemplate (behaviorID INT32, templateID INT32, effectID INT32, effectHandle TEXT4); INSERT INTO BehaviorTemplate VALUES (10,1,0,NULL),(11,1,0,NULL);"
                "CREATE TABLE BehaviorParameter (behaviorID INT32, parameterID TEXT4, value REAL); INSERT INTO BehaviorParameter VALUES (10,'min damage',1),(11,'action',10);"
                "CREATE TABLE ObjectSkills (objectTemplate INT32, skillID INT32, castOnType INT32); INSERT INTO ObjectSkills VALUES (5,1,0);"
                "CREATE TABLE ItemSetSkills (SkillSetID INT32, SkillID INT32, SkillCastType INT32); INSERT INTO ItemSetSkills VALUES (1,1,0);"
                "CREATE TABLE ItemSets (setID INT32, itemIDs TEXT4, skillSetWith2 INT32); INSERT INTO ItemSets VALUES (1,'5',1);"
                "CREATE TABLE SkillSets (id INT32, slot1 INT32, slot2 INT32, slot3 INT32, slot4 INT32); INSERT INTO SkillSets VALUES (1,1,NULL,NULL,NULL);"
                "CREATE TABLE BuffDefinitions (ID INT32, Priority REAL); INSERT INTO BuffDefinitions VALUES (1,1);"
                "CREATE TABLE BuffParameters (BuffID INT32, ParameterName TEXT4, NumberValue REAL, StringValue TEXT4); INSERT INTO BuffParameters VALUES (1,'overtime',NULL,'1,20,3.0,1');"
                "CREATE TABLE MissionTasks (id INT32, taskType INT32, target INT32, targetGroup TEXT4, taskParam1 TEXT4, uid INT32); INSERT INTO MissionTasks VALUES (1,10,0,'','1',1),(1,10,0,'','1',2),(1,21,1,'','',3);");
        for (const char* to : {"a", "b", "open"}) db.copy_to(file(to));
    }
    auto run = [](const std::string& path, const std::string& sql) { DbManager db; db.open(path); db.exec(sql); };
    // Skill 35 is one the game itself casts. 36 -> 12 -> 13 and 14 -> 13 again. Only 13 differs, three steps from the
    // skill; 14 is the same behavior in both and refers to nothing new.
    auto mod = [](const char* damage) {
        return std::string("INSERT INTO SkillBehavior VALUES (36,12,'36,1;34',2); INSERT INTO BehaviorTemplate VALUES (12,1,0,NULL),(13,1,0,NULL),(14,1,0,NULL);"
                           "INSERT INTO BehaviorParameter VALUES (12,'behavior 1',13),(12,'bahavior 2',14),(12,'max damage',13),(14,'on_success',10),(13,'chain_action',12),(13,'min damage',") + damage + ");"
               "UPDATE BehaviorParameter SET value=12 WHERE behaviorID=11 AND parameterID='action';"
               "INSERT INTO ObjectSkills VALUES (6,36,0);";
    };
    run(file("a"), mod("3"));
    run(file("b"), mod("4") + "UPDATE ObjectSkills SET objectTemplate=7 WHERE objectTemplate=6; UPDATE BehaviorParameter SET value=10 WHERE behaviorID=11; INSERT INTO ItemSetSkills VALUES (1,36,0);"
                              "UPDATE SkillSets SET slot3=36; UPDATE BuffParameters SET StringValue='1,36,3.0,1,36,36,36,36,13,2,3,4'; UPDATE MissionTasks SET taskParam1='1,36' WHERE uid=1; UPDATE MissionTasks SET target=36, targetGroup='36,34' WHERE uid=3;");
    DbManager db;
    db.open(file("open"));
    const std::vector<MergeSource> sources{{"a", file("a")}, {"b", file("b")}};
    MergePlan plan = plan_merge(db, file("base"), sources);
    std::set<std::string> clashes;
    for (const NumberClash& c : plan.clashes) clashes.insert(c.table + std::to_string(c.number) + (c.can_change ? "" : "!"));
    CHECK((clashes == std::set<std::string>{"SkillBehavior36", "BehaviorTemplate12", "BehaviorTemplate13"}));
    const NewNumbers numbers = new_numbers(db, sources, plan.clashes);
    CHECK(numbers.size() == 3 && numbers.at({1, "SkillBehavior", 36}) == 37 && numbers.at({1, "BehaviorTemplate", 12}) == 15 && numbers.at({1, "BehaviorTemplate", 13}) == 16);
    plan = plan_merge(db, file("base"), sources, numbers);
    CHECK(plan.clashes.empty() && std::none_of(plan.items.begin(), plan.items.end(), [](const MergeItem& i) { return i.conflict; }));
    QUndoStack undo;
    Editor editor(db, &undo);
    CHECK(editor.run("Merge", [&](Batch& b) { apply_merge(b, plan); }));
    auto text = [&](const std::string& sql) { return db.first(sql).toString().toStdString(); };
    auto parameters = [&](int behavior) { return text("SELECT group_concat(p, ' ') FROM (SELECT parameterID || '=' || CAST(value AS INT) p FROM BehaviorParameter WHERE behaviorID=" + std::to_string(behavior) + " ORDER BY parameterID);"); };
    CHECK(text("SELECT group_concat(behaviorID || ':' || oomSkillID, ' ') FROM (SELECT * FROM SkillBehavior WHERE skillID>35 ORDER BY skillID);") == "12:36,1;34 15:37,1;34");
    CHECK(parameters(12) == "bahavior 2=14 behavior 1=13 max damage=13" && parameters(15) == "bahavior 2=14 behavior 1=16 max damage=13");
    CHECK(parameters(13) == "chain_action=12 min damage=3" && parameters(16) == "chain_action=15 min damage=4" && parameters(11) == "action=12" && parameters(14) == "on_success=10");
    CHECK(text("SELECT typeof(value) FROM BehaviorParameter WHERE behaviorID=15 AND parameterID='behavior 1';") == "real");
    CHECK(text("SELECT skillID FROM ObjectSkills WHERE objectTemplate=6;") == "36" && text("SELECT skillID FROM ObjectSkills WHERE objectTemplate=7;") == "37");
    CHECK(text("SELECT SkillID FROM ItemSetSkills WHERE SkillID>1;") == "37" && text("SELECT slot3 FROM SkillSets;") == "37" && text("SELECT skillSetWith2 FROM ItemSets;") == "1");
    CHECK(text("SELECT StringValue FROM BuffParameters;") == "1,36,3.0,1,37,36,36,36,13,2,3,4");
    CHECK(text("SELECT taskParam1 FROM MissionTasks WHERE uid=1;") == "1,37" && text("SELECT target || ' ' || targetGroup FROM MissionTasks WHERE uid=3;") == "37 37,34");
    undo.undo();

    // Who names them. Mod b, as it was made
    {
        DbManager b;
        b.open(file("b"), false);
        Names names(b);
        auto found = [&](const char* parent, qlonglong n) {
            QStringList out;
            for (const Use& u : uses_of(b, names, parent, n)) out << QString::fromStdString(u.table + "." + u.column + ">" + u.owner) + QString::number(u.key);
            out.sort();
            return out.join(" ");
        };
        CHECK(found("SkillBehavior", 36) == "BuffParameters.StringValue>BuffDefinitions1 ItemSetSkills.SkillID>ItemSets1 MissionTasks.target>Missions1 MissionTasks.targetGroup>Missions1 MissionTasks.taskParam1>Missions1 ObjectSkills.skillID>Objects7 SkillBehavior.oomSkillID>SkillBehavior36 SkillSets.slot3>SkillSets1");
        CHECK(found("BehaviorTemplate", 13) == "BehaviorParameter.value>BehaviorTemplate12");  // not the 13 of its damage
        CHECK(found("SkillBehavior", 3).isEmpty() && found("SkillBehavior", 0).isEmpty());
        CHECK(skills_with_behavior(b, 14) == std::vector<qlonglong>{36} && skills_with_behavior(b, 10) == (std::vector<qlonglong>{1, 34, 36}));
        UsesView view(b, names);
        std::pair<std::string, qlonglong> opened;
        QObject::connect(&view, &UsesView::open_record, [&](const std::string& t, qlonglong k) { opened = {t, k}; });
        view.show_thing("BehaviorTemplate", 14);
        const QTreeWidget* tree = view.tree();
        CHECK(tree->topLevelItemCount() == 2);
        view.activate(tree->topLevelItem(0)->child(0));
        CHECK(opened == std::pair(std::string("SkillBehavior"), 36LL));
        view.activate(tree->topLevelItem(1)->child(0));  // into behavior 12
        CHECK(tree->topLevelItem(1)->child(0)->data(2, Qt::DisplayRole).toString() == "12");
        view.back();
        CHECK(tree->topLevelItem(1)->child(0)->data(2, Qt::DisplayRole).toString() == "14");
    }

    // The one the game casts by itself is not given another number, and no other thing gets it
    {
        for (const char* m : {"c", "d"}) { DbManager from; from.open(file("base")); from.copy_to(file(m)); }
        run(file("c"), "INSERT INTO SkillBehavior VALUES (35,10,'',3);");
        run(file("d"), "INSERT INTO SkillBehavior VALUES (35,10,'',4);");
        const std::vector<MergeSource> two{{"c", file("c")}, {"d", file("d")}};
        const MergePlan fixed = plan_merge(db, file("base"), two);
        CHECK(fixed.clashes.size() == 1 && !fixed.clashes[0].can_change && new_numbers(db, two, fixed.clashes).empty());
        CHECK(new_numbers(db, two, {{"SkillBehavior", "skillID", 34, {0, 1}}}).at({1, "SkillBehavior", 34}) == 36);
    }

    // Files
    Numbers changed;
    changed.set("SkillBehavior", 36, 1370);
    changed.set("ItemSetSkills", 36, 200);
    changed.set("Objects", 36, 20000);
    std::vector<NumberUse> uses;
    const QByteArray script = "local skillID = 36 -- \xFC\r\nself:CastSkill{skillID = 36, optionalTargetID = 36}\nself:SetVar(\"skillID\", 36)\nself:SetVar(\"skillSet\", 36)\nCONSTANTS[\"IMPACT_SKILL\"] = {34, 36, 36}\n"
                              "if a.iSkillID == 36 then mobsKilled = 36 end\nself:AddSkill{36}\nCONSTANTS[\"INDEX_SKILLZ\"] = 36\nskillTime = 36\nskillID = 360\nx = 1.36\n";
    CHECK(with_numbers("res/scripts/a.lua", script, changed, uses) ==
          "local skillID = 1370 -- \xFC\r\nself:CastSkill{skillID = 1370, optionalTargetID = 36}\nself:SetVar(\"skillID\", 1370)\nself:SetVar(\"skillSet\", 200)\nCONSTANTS[\"IMPACT_SKILL\"] = {34, 1370, 1370}\n"
          "if a.iSkillID == 1370 then mobsKilled = 36 end\nself:AddSkill{1370}\nCONSTANTS[\"INDEX_SKILLZ\"] = 36\nskillTime = 36\nskillID = 360\nx = 1.36\n");
    CHECK(std::count_if(uses.begin(), uses.end(), [](const NumberUse& u) { return u.changed; }) == 8);
    CHECK(std::count_if(uses.begin(), uses.end(), [](const NumberUse& u) { return !u.changed && u.table == "SkillBehavior"; }) == 4 && uses.front().where == "line 1");
    uses.clear();
    CHECK(with_numbers("a.lutriggers", "<command id=\"CastSkill\" target=\"target\" args=\"36\" />\n<command id=\"other\" args=\"36\" /><command args='36,1' id='castskill'/>", changed, uses) ==
          "<command id=\"CastSkill\" target=\"target\" args=\"1370\" />\n<command id=\"other\" args=\"36\" /><command args='1370,1' id='castskill'/>");
    CHECK(uses.size() == 2 && uses[1].where == "line 2");
    {
        lu::assets::LvlFile lvl;
        lvl.version = 45;
        lvl.has_objects = true;
        for (uint32_t lot : {36u, 7u}) {
            auto& o = lvl.objects.emplace_back();
            o.object_id = lot;
            o.lot = lot;
            o.config_text = "skillNum=1:36\nspawntemplate=1:36\nother=1:36\nname=0:36";
            o.config = lu::assets::ldf_parse_name_value(o.config_text);
        }
        auto as_bytes = [](const std::vector<uint8_t>& v) { return QByteArray(reinterpret_cast<const char*>(v.data()), static_cast<qsizetype>(v.size())); };
        const QByteArray bytes = as_bytes(lu::assets::lvl_write(lvl));
        uses.clear();
        const QByteArray now = with_numbers("a.lvl", bytes, changed, uses);
        const auto read = lu::assets::lvl_parse({reinterpret_cast<const uint8_t*>(now.constData()), static_cast<size_t>(now.size())});
        CHECK(uses.size() == 5 && read.objects.at(0).lot == 20000 && read.objects.at(1).lot == 7);
        CHECK(read.objects.at(1).config_text == "skillNum=1:1370\nspawntemplate=1:20000\nother=1:36\nname=0:36");
        CHECK(with_numbers("a.lvl", bytes, Numbers(), uses) == bytes);
        uses.clear();
        CHECK(with_numbers("a.lvl", "nonsense", changed, uses) == "nonsense" && uses.size() == 1 && uses[0].table.empty());
    }

    // Through the window: two packages, one with files
    {
        Names names(db);
        ReviewPanel review(editor, names);
        ModPackage pa = make_package(file("base"), file("a"), {}, {}), pb = make_package(file("base"), file("b"), {}, {});
        pa.name = "A";
        pb.name = "B";
        pb.texts.push_back({"SkillBehavior_36_name", "en_US", {}, "Bang"});
        QFile lua(dir.filePath("x.lua"));
        CHECK(lua.open(QIODevice::WriteOnly) && lua.write("skillID = 36\n"));
        lua.close();
        write_package_file(dir.filePath("a.cdpackage"), pa, {});
        write_package_file(dir.filePath("b.cdpackage"), pb, {{"res/scripts/x.lua", dir.filePath("x.lua")}});
        MergePanel panel(editor, names);
        CHECK(panel.add_source(dir.filePath("a.cdpackage")) && panel.add_source(dir.filePath("b.cdpackage")) && panel.compare());
        panel.give_new_numbers();
        QDir().mkpath(dir.filePath("out"));
        CHECK(panel.save_files(dir.filePath("out")) && !panel.save_files(dir.filePath("out")));  // never over something
        CHECK(panel.merge());
        DbManager merged;
        db.copy_to(file("merged"));
        undo.undo();
        CHECK(QDir(dir.filePath("out")).entryList(QDir::Files).size() == 2);
        const QString saved = dir.filePath("out/B (new numbers).cdpackage");
        const ModPackage now = read_package_file(saved);
        CHECK(ZipReader(saved).read("res/scripts/x.lua") == "skillID = 37\n" && now.texts.at(0).phrase == "SkillBehavior_37_name" && now.new_numbers.at("SkillBehavior") == std::set<qlonglong>{37});
        // With the saved one nothing clashes any more, and the outcome is the same
        MergePanel again(editor, names);
        CHECK(again.add_source(dir.filePath("a.cdpackage")) && again.add_source(saved) && again.compare() && again.plan().clashes.empty() && again.merge());
        CHECK(compare(db, file("merged")).empty());
        undo.undo();
    }
}

// Every skill and behavior of a real database gets another number: all still belongs together
static void test_all_new_numbers(const char* path) {
    DbManager db;
    db.open(path, false);
    Numbers numbers;
    std::map<std::string, qlonglong> known{{"SkillBehavior", 0}, {"BehaviorTemplate", 0}, {"Objects", 0}, {"Preconditions", 0}, {"Missions", 0}};
    std::map<std::string, std::set<qlonglong>> all;
    constexpr qlonglong kFar = 4000000;
    for (const Parent& p : parents())
        if (known.contains(p.table))
            for (qlonglong n : all[p.table] = numbers_of(db, p.table, p.column)) numbers.set(p.table, n, n + kFar);
    // What may still name a skill: nothing but the columns known not to
    std::map<std::string, int> moved;
    std::map<qlonglong, std::vector<qlonglong>> before, after;
    for (const auto& table : db.table_names()) {
        const auto columns = db.column_names(table);
        db.query("SELECT * FROM " + DbManager::quoted(table) + ";", [&](sqlite3_stmt* s) {
            std::vector<QVariant> row;
            for (size_t i = 0; i < columns.size(); ++i) row.push_back(db.value(s, static_cast<int>(i)));
            const auto old = row;
            numbers.change(table, columns, row);
            for (size_t i = 0; i < columns.size(); ++i)
                if (row[i] != old[i]) ++moved[table + "." + columns[i]];
            if (table == "BehaviorParameter" && QByteArray(parameter_parent(old[1].toString())) == "BehaviorTemplate") {
                before[old[0].toLongLong()].push_back(old[2].toLongLong());
                after[row[0].toLongLong()].push_back(row[2].toLongLong());
            }
        });
    }
    int links = 0;
    for (const auto& [from, to] : before) {
        const auto& now = after.at(from + kFar);
        for (size_t i = 0; i < to.size(); ++i) {
            links += all["BehaviorTemplate"].contains(to[i]);
            CHECK(now.at(i) == (all["BehaviorTemplate"].contains(to[i]) ? to[i] + kFar : to[i]));
        }
    }
    CHECK(links > 50000);
    for (const char* c : {"SkillBehavior.skillID", "SkillBehavior.behaviorID", "SkillBehavior.oomSkillID", "ObjectSkills.skillID", "ItemSetSkills.SkillID", "MissionTasks.taskParam1", "BuffParameters.StringValue",
                          "BehaviorTemplate.behaviorID", "ItemComponent.reqPrecondition", "Preconditions.targetLOT", "ItemComponent.currencyCosts", "Missions.randomPool"})
        CHECK(moved[c] > 0);
    if (db.has_table("SkillSets")) CHECK(moved["SkillSets.slot1"] == 10 && moved["SkillSets.slot4"] > 0);
    {
        std::map<std::string, std::vector<std::string>> columns;
        for (const auto& t : db.table_names()) columns[t] = db.column_names(t);
        auto own = [&](const char* thing) {
            QStringList out;
            for (const auto& [t, c] : rows_of_thing(thing, columns)) out << QString::fromStdString(t + "." + c);
            out.sort();
            printf("  %s: %s\n", thing, qPrintable(out.join(" ")));
            return out;
        };
        CHECK(!own("Objects").contains("LootTable.itemid") && own("Objects").contains("ComponentsRegistry.id") && own("Missions").contains("MissionTasks.id") && own("LootTableIndex").contains("LootTable.LootTableIndex"));
        own("SkillBehavior");
        CHECK(own("BehaviorTemplate").contains("BehaviorParameter.behaviorID"));
    }
    // Every row that names an object, a skill or a mission by a foreign key is among its uses
    Names names(db);
    QElapsedTimer time;
    time.start();
    int things = 0;
    for (const auto& [parent, table, column, step] : {std::tuple{"SkillBehavior", "ObjectSkills", "skillID", 60}, {"Objects", "LootTable", "itemid", 400}, {"Missions", "MissionNPCComponent", "missionID", 60}, {"BehaviorTemplate", "SkillBehavior", "behaviorID", 90}}) {
        int i = 0;
        for (qlonglong n : numbers_of(db, table, column)) {
            if (i++ % step) continue;
            ++things;
            const auto uses = uses_of(db, names, parent, n);
            CHECK(std::count_if(uses.begin(), uses.end(), [&](const Use& u) { return u.table == table && u.column == column; }) == db.first(std::string("SELECT COUNT(*) FROM ") + table + " WHERE " + column + "=?;", {n}).toInt());
        }
    }
    printf("  uses: %d things, %lld ms each\n", things, time.elapsed() / std::max(things, 1));
    printf("  new numbers: %d behavior links, %zu columns changed\n", links, moved.size());
}

// Packages and whole databases in one list, with an order and files
static void test_mod_list() {
    QTemporaryDir dir;
    auto file = [&](const char* name) { return dir.filePath(name).toStdString(); };
    {
        DbManager db;
        db.open(file("base.sqlite"));
        db.exec("CREATE TABLE Objects (id INT32, name TEXT4, type TEXT4); INSERT INTO Objects VALUES (1,'one','t'),(2,'two','t'),(3,'three','t'),(4,'four','t');");
        for (const char* to : {"a.sqlite", "b.sqlite", "c.sqlite", "open.sqlite"}) db.copy_to(file(to));
    }
    auto run = [](const std::string& path, const char* sql) { DbManager db; db.open(path); db.exec(sql); };
    run(file("a.sqlite"), "UPDATE Objects SET name='one a' WHERE id=1; DELETE FROM Objects WHERE id=3; UPDATE Objects SET name='four a' WHERE id=4; INSERT INTO Objects VALUES (10,'new a','t');");
    run(file("b.sqlite"), "UPDATE Objects SET name='one b' WHERE id=1; UPDATE Objects SET name='three b' WHERE id=3; DELETE FROM Objects WHERE id=4; INSERT INTO Objects VALUES (10,'new b','t');");
    run(file("c.sqlite"), "UPDATE Objects SET type='c' WHERE id=2;");
    run(file("open.sqlite"), "UPDATE Objects SET name='two open' WHERE id=2; INSERT INTO Objects VALUES (20,'mine','t');");
    ModPackage pa = make_package(file("base.sqlite"), file("a.sqlite"), {}, {}), pc = make_package(file("base.sqlite"), file("c.sqlite"), {}, {});
    pa.name = "A";
    pc.name = "C";
    auto put = [&](const char* name, const char* text) { QFile f(dir.filePath(name)); CHECK(f.open(QIODevice::WriteOnly) && f.write(text) > 0); };
    put("a.lua", "-- a");
    put("c.lua", "-- c");
    write_package_file(dir.filePath("a.cdpackage"), pa, {{"res/scripts/x.lua", dir.filePath("a.lua")}});
    write_package_file(dir.filePath("c.cdpackage"), pc, {{"res/scripts/x.lua", dir.filePath("c.lua")}});
    for (const char* f : {"mesh", "textures", "scripts"}) QDir().mkpath(dir.filePath(QString("res/") + f));

    DbManager db;
    db.open(file("open.sqlite"));
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    MergePanel panel(editor, names);
    ModsPanel mods(editor);
    int installed = 0;
    QObject::connect(&panel, &MergePanel::install_files, &mods, [&](const QString& p) { installed += mods.install(p, false); });
    auto text = [&](const std::string& sql) { return db.first(sql).toString(); };
    CHECK(panel.add_source(dir.filePath("a.cdpackage")) && panel.add_source(dir.filePath("b.sqlite")) && panel.add_source(dir.filePath("c.cdpackage")));
    CHECK(!panel.compare() && panel.set_base(dir.filePath("base.sqlite")) && panel.compare() && panel.compare());
    CHECK(panel.plan().clashes.size() == 1);
    panel.give_new_numbers();
    CHECK(panel.plan().clashes.empty());
    panel.decide_by_order();
    CHECK(std::none_of(panel.plan().items.begin(), panel.plan().items.end(), [](const MergeItem& i) { return i.conflict && !i.decided; }));
    const std::string before = file("before.sqlite");
    db.copy_to(before);
    CHECK(panel.merge() && installed == 2);
    CHECK(text("SELECT group_concat(id || name || type, ' ') FROM (SELECT * FROM Objects ORDER BY id);") == "1one bt 2two openc 3three bt 10new at 11new bt 20minet");
    auto script = [&] { QFile f(dir.filePath("res/scripts/x.lua")); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
    CHECK(script() == "-- c" && mods.tree()->topLevelItemCount() == 2);
    undo.undo();
    CHECK(compare(db, before).empty());

    // The other way round: b first, so a wins, and c's file is under a's
    panel.move(0, 1);
    panel.move(1, 1);
    CHECK(panel.compare());
    panel.give_new_numbers();
    panel.decide_by_order();
    CHECK(panel.merge() && installed == 4 && script() == "-- a");
    CHECK(text("SELECT group_concat(id || name || type, ' ') FROM (SELECT * FROM Objects ORDER BY id);") == "1one at 2two openc 4four at 10new bt 11new at 20minet");
    undo.undo();
    CHECK(compare(db, before).empty());
}

// Out again with rows and texts, in any order, and a newer version in place of an older one
static void test_mods_in_database() {
    QTemporaryDir dir;
    auto file = [&](const char* name) { return dir.filePath(name).toStdString(); };
    auto locale = [&](const char* name, const QByteArray& phrases) {
        QFile out(dir.filePath(name));
        CHECK(out.open(QIODevice::WriteOnly));
        out.write("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<localization version=\"1.200000\">\n    <locales count=\"1\">\n        <locale>en_US</locale>\n    </locales>\n    <phrases count=\"9\">\n" + phrases + "    </phrases>\n</localization>\n");
    };
    auto phrase = [](const char* id, const char* en) { return QByteArray("        <phrase id=\"") + id + "\">\n            <translation locale=\"en_US\">" + en + "</translation>\n        </phrase>\n"; };
    {
        DbManager db;
        db.open(file("base.sqlite"));
        db.exec("CREATE TABLE Objects (id INT32, name TEXT4, type TEXT4, scale REAL); INSERT INTO Objects VALUES (1,'one','t',1),(2,'two','t',1),(3,'thr\xC3\xA9\xC3\xA9','t',1);"
                "CREATE TABLE ObjectSkills (objectTemplate INT32, skillID INT32, castOnType INT32); INSERT INTO ObjectSkills VALUES (1,7,0);");
        for (const char* to : {"a.sqlite", "a2.sqlite", "b.sqlite", "open.sqlite"}) db.copy_to(file(to));
    }
    auto run = [](const std::string& path, const std::string& sql) { DbManager db; db.open(path); db.exec(sql); };
    const QByteArray one = phrase("Objects_1_name", "One");
    locale("base.xml", one);
    locale("open.xml", one);
    locale("a.xml", phrase("Objects_1_name", "One A") + phrase("Objects_10_name", "New A"));
    locale("a2.xml", one + phrase("Objects_10_name", "New A2") + phrase("Objects_12_name", "Another"));
    locale("b.xml", phrase("Objects_1_name", "One B") + phrase("Objects_10_name", "New B"));
    run(file("a.sqlite"), "UPDATE Objects SET name='one a', scale=2 WHERE id=1; DELETE FROM Objects WHERE id=3; INSERT INTO Objects VALUES (10,'new a','t',1); INSERT INTO ObjectSkills VALUES (10,7,0),(2,7,1);");
    // The second version no longer takes 3 out or changes 1, and has one thing more: under the number the first got here
    run(file("a2.sqlite"), "INSERT INTO Objects VALUES (10,'new a2','t',3),(11,'another','t',1); INSERT INTO ObjectSkills VALUES (10,7,0),(11,7,0);");
    run(file("b.sqlite"), "UPDATE Objects SET name='one b' WHERE id=1; INSERT INTO Objects VALUES (10,'new b','t',1);");
    auto package = [&](const char* name, const char* from, const char* text, const char* version, const char* to) {
        ModPackage p = make_package(file("base.sqlite"), file(from), dir.filePath("base.xml"), dir.filePath(text));
        p.name = name;
        p.version = version;
        write_package_file(dir.filePath(to), p, {});
    };
    package("A", "a.sqlite", "a.xml", "1", "a.cdpackage");
    package("A", "a2.sqlite", "a2.xml", "2", "a2.cdpackage");
    package("B", "b.sqlite", "b.xml", "1", "b.cdpackage");

    DbManager db;
    db.open(file("open.sqlite"));
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    names.locale().load(dir.filePath("open.xml"));
    editor.set_locale(&names.locale());
    ModsPanel mods(editor);
    const std::string before = file("before.sqlite");
    db.copy_to(before);
    auto all = [&] { return db.first("SELECT group_concat(id || name || CAST(scale AS INT), ' ') FROM (SELECT * FROM Objects ORDER BY id);").toString().toStdString(); };
    auto skills = [&] { return db.first("SELECT group_concat(objectTemplate, ' ') FROM (SELECT * FROM ObjectSkills ORDER BY objectTemplate);").toString().toStdString(); };
    auto put = [&](std::initializer_list<const char*> files) {
        MergePanel panel(editor, names);
        for (const char* f : files) CHECK(panel.add_source(dir.filePath(f)));
        CHECK(panel.compare());
        if (!panel.plan().clashes.empty()) panel.give_new_numbers();
        panel.decide_by_order();
        CHECK(panel.merge());
        mods.reload();
    };
    const std::string untouched = all();
    put({"b.cdpackage", "a.cdpackage"});
    CHECK(all() == "1one a2 2two1 10new b1 11new a1" && skills() == "1 2 11" && names.locale().text("Objects_1_name") == "One A" && names.locale().text("Objects_11_name") == "New A");
    CHECK(mods.tree()->topLevelItemCount() == 2 && mods.tree()->topLevelItem(0)->text(0) == "A" && db_mods(db).size() == 2);
    // The one below goes first: what the other put on top stays, and then the first value comes back
    CHECK(mods.remove("B", false) && all() == "1one a2 2two1 11new a1" && names.locale().text("Objects_10_name").isNull());
    CHECK(mods.remove("A", false) && all() == untouched && skills() == "1" && names.locale().text("Objects_1_name") == "One" && names.locale().text("Objects_11_name").isNull());
    CHECK(compare(db, before).empty() && mods.tree()->topLevelItemCount() == 0 && !mods.remove("A", false));
    undo.undo();
    undo.undo();
    CHECK(all() == "1one a2 2two1 10new b1 11new a1" && db_mods(db).size() == 2 && names.locale().text("Objects_1_name") == "One A");
    // The other way round
    mods.reload();
    CHECK(mods.remove("A", false) && all().starts_with("1one b1 ") && mods.remove("B", false) && all() == untouched);
    undo.undo();
    undo.undo();

    // Version 2: the same number here for the same thing, a free one for the new, and what it no longer does is as before
    put({"a2.cdpackage"});
    CHECK(all() == "1one b1 2two1 3thr\xC3\xA9\xC3\xA9" "1 10new b1 11new a23 12another1" && skills() == "1 11 12");
    CHECK(names.locale().text("Objects_1_name") == "One B" && names.locale().text("Objects_11_name") == "New A2");
    CHECK(db_mods(db).size() == 2 && db_mods(db).back().package.version == "2");
    // Again the same: nothing doubles
    put({"a2.cdpackage"});
    CHECK(all() == "1one b1 2two1 3thr\xC3\xA9\xC3\xA9" "1 10new b1 11new a23 12another1" && db_mods(db).size() == 2);
    // What somebody changed since stays
    CHECK(editor.set("Objects", db.first("SELECT rowid FROM Objects WHERE id=1;").toLongLong(), "name", "by hand"));
    CHECK(mods.remove("B", false) && all().starts_with("1by hand1 "));
    CHECK(mods.remove("A", false) && all() == "1by hand1 2two1 3thr\xC3\xA9\xC3\xA9" "1");
    // The game never sees the list
    prepare_mods(db);
    put({"a.cdpackage"});
    write_fdb(db, file("out.fdb"));
    fdb_to_sqlite(file("out.fdb"), file("out.sqlite"));
    DbManager out;
    out.open(file("out.sqlite"), false);
    CHECK(!out.has_table("_mods") && db.has_table("_mods"));
    while (undo.canUndo()) undo.undo();
    CHECK(compare(db, before).empty() && db_mods(db).empty());
}

static void test_zip_and_mods() {
    QTemporaryDir dir;
    auto put = [](const QString& path, const QByteArray& bytes) {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        CHECK(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
    };
    auto get = [](const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)");
    };
    auto refused = [](const auto& step) {
        try { step(); } catch (const DbError&) { return true; }
        return false;
    };
    auto pack = [&](const char* name, std::initializer_list<std::pair<const char*, QByteArray>> files) {
        ZipWriter out(dir.filePath(name));
        for (const auto& [n, bytes] : files) out.add(QString::fromUtf8(n), bytes);
        out.finish();
        return dir.filePath(name);
    };

    // Zip
    QByteArray noise(70000, 0);
    for (qsizetype i = 0; i < noise.size(); ++i) noise[i] = static_cast<char>((i * 7919 + i / 3) >> 3);
    const QByteArray long_text = QByteArray("LEGO ").repeated(50000);
    const QString zip = pack("z.zip", {{"a.txt", long_text}, {"n/\xC3\xBC.bin", noise}, {"empty", ""}});
    CHECK(ZipReader::is_zip(zip) && QFileInfo(zip).size() < 80000);
    {
        const ZipReader in(zip);
        CHECK(in.entries().size() == 3 && in.read("a.txt") == long_text && in.read(QString::fromUtf8("n/\xC3\xBC.bin")) == noise && in.read("empty").isEmpty());
        CHECK(!in.has("b") && refused([&] { in.read("b"); }));
    }
    // Damaged in any place: an error, or the right content, never something else
    const QByteArray whole = get(zip);
    for (qsizetype at = 0; at < whole.size(); at += at < 200 || at > whole.size() - 400 ? 1 : 977) {
        QByteArray bad = whole;
        bad[at] = static_cast<char>(bad[at] ^ 0x55);
        put(dir.filePath("bad.zip"), bad);
        try {
            const ZipReader in(dir.filePath("bad.zip"));
            for (const auto& e : in.entries()) {
                const QByteArray b = in.read(e.name);
                CHECK(b == long_text || b == noise || b.isEmpty());
            }
        } catch (const DbError&) {}
        if (at % 50 == 0) {
            put(dir.filePath("bad.zip"), whole.left(at));
            CHECK(refused([&] { ZipReader in(dir.filePath("bad.zip")); }));
        }
    }

    // Names
    CHECK(allowed_file("res\\mesh\\My Mod\\hat.nif") == "res/mesh/My Mod/hat.nif" && allowed_file("RES/scripts/x.lua") == "res/scripts/x.lua");
    for (const char* bad : {"hat.nif", "../res/x.nif", "res/../x.nif", "res/a/../../x", "/res/x", "C:/res/x", "res/C:/x", "res//x", "res/", "res", "locale/locale.xml", "res/x.exe", "res/x.DLL", "res/a.nif.bat",
                            "res/nul", "res/CON.nif", "res/a./x", "res/a /x", "res/x\n.nif", "res/x:stream", "res/cdclient.fdb", "res/CDClient.sqlite", "res\\..\\boot.cfg"}) {
        QString why;
        CHECK(allowed_file(bad, &why).isEmpty() && !why.isEmpty());
    }

    // Mods
    const QString client = dir.filePath("client");
    put(client + "/res/mesh/Hat.NIF", "original hat");
    put(client + "/res/textures/a.dds", "original a");
    QFile::setPermissions(client + "/res/mesh/Hat.NIF", QFile::ReadOwner);
    CHECK(QFile::link(client + "/res/textures/a.dds", client + "/res/textures/link.dds") || true);
    auto state = [&] {
        QStringList out;
        for (QDirIterator i(client + "/res", QDir::Files, QDirIterator::Subdirectories); i.hasNext();) {
            const QString p = i.next();
            out << p.mid(client.size()) + "=" + get(p);
        }
        out.sort();
        return out;
    };
    const QStringList untouched = state();
    const QString one = pack("one.zip", {{"res/mesh/hat.nif", "hat 1"}, {"res/mesh/one/new.nif", "new 1"}}), two = pack("two.zip", {{"res/mesh/HAT.nif", "hat 2"}, {"res/textures/a.dds", "original a"}});
    const ZipReader z1(one), z2(two);
    const QStringList f1{"res/mesh/hat.nif", "res/mesh/one/new.nif"}, f2{"res/mesh/HAT.nif", "res/textures/a.dds"};
    {
        ClientMods mods(client);
        const auto plan = mods.plan(z1, f1);
        CHECK(plan.fresh == QStringList{"res/mesh/one/new.nif"} && plan.replaces == QStringList{"res/mesh/hat.nif"} && plan.over.empty());
        mods.install({"", "One", "1", "A", {}}, z1, f1);
        CHECK(get(client + "/res/mesh/Hat.NIF") == "hat 1" && get(client + "/res/mesh/one/new.nif") == "new 1" && !QFileInfo::exists(client + "/res/mesh/hat.nif/") && mods.altered().isEmpty());
        CHECK(QDir(client + "/res/mesh").entryList(QDir::Files).size() == 1);  // the same file, not one more in another case
        const auto over = mods.plan(z2, f2);
        CHECK(over.over.size() == 1 && over.over[0].second == "One" && over.same.size() == 1);
        mods.install({"", "Two", "1", "B", {}}, z2, f2);
        CHECK(get(client + "/res/mesh/Hat.NIF") == "hat 2");
    }
    for (const bool first_below : {true, false}) {  // from the file again, and removed in either order
        ClientMods mods(client);
        CHECK(mods.mods().size() == 2 && mods.mods()[0].name == "One");
        CHECK(mods.remove(mods.mods()[first_below ? 0 : 1].id).isEmpty());
        CHECK(get(client + "/res/mesh/Hat.NIF") == (first_below ? "hat 2" : "hat 1") && QFileInfo::exists(client + "/res/mesh/one") == !first_below);
        CHECK(ClientMods(client).mods().size() == 1);
        CHECK(QDir(client + "/client_mods/files").entryList(QDir::Dirs | QDir::NoDotAndDotDot) == QStringList{mods.mods()[0].id});  // the files of the other one are kept
        mods.remove(mods.mods()[0].id);
        CHECK(state() == untouched && mods.mods().empty() && !QFileInfo::exists(client + "/client_mods/original") && QDir(client + "/client_mods/files").isEmpty());
        if (first_below) {
            mods.install({"", "One", "1", "A", {}}, z1, f1);
            mods.install({"", "Two", "1", "B", {}}, z2, f2);
        }
    }
    {   // A new version takes the place of the old one; what was changed by hand is put aside
        ClientMods mods(client);
        mods.install({"", "One", "1", "A", {}}, z1, f1);
        const QString next = pack("next.zip", {{"res/mesh/one/other.nif", "other"}});
        mods.install({"", "one", "2", "A", {}}, ZipReader(next), {"res/mesh/one/other.nif"});
        CHECK(mods.mods().size() == 1 && mods.mods()[0].version == "2" && get(client + "/res/mesh/Hat.NIF") == "original hat" && !QFileInfo::exists(client + "/res/mesh/one/new.nif"));
        put(client + "/res/mesh/one/other.nif", "by hand");
        CHECK(mods.altered() == QStringList{"res/mesh/one/other.nif"});
        CHECK(mods.remove(mods.mods()[0].id) == QStringList{"res/mesh/one/other.nif"} && get(client + "/client_mods/changed/res/mesh/one/other.nif") == "by hand" && state() == untouched);

        // What cannot be installed changes nothing: a folder in the way, a bad name, damaged content
        const QString folder = pack("folder.zip", {{"res/textures/a.dds", "x"}, {"res/mesh", "x"}});
        CHECK(refused([&] { mods.install({"", "F", "", "", {}}, ZipReader(folder), {"res/textures/a.dds", "res/mesh"}); }) && state() == untouched && mods.mods().empty());
        CHECK(refused([&] { mods.install({"", "F", "", "", {}}, z1, {"../x"}); }) && refused([&] { mods.install({"", "F", "", "", {}}, z1, {}); }));
        // A file where a folder is needed: found out while writing, and taken back
        put(client + "/res/block", "a file");
        const QStringList with_block = state();
        const QString blocked = pack("blocked.zip", {{"res/a_first.txt", "x"}, {"res/block/y.txt", "y"}, {"res/mesh/hat.nif", "z"}});
        CHECK(refused([&] { mods.install({"", "B", "", "", {}}, ZipReader(blocked), {"res/a_first.txt", "res/block/y.txt", "res/mesh/hat.nif"}); }) && state() == with_block && ClientMods(client).mods().empty());
    }
    put(client + "/client_mods/state.json", "{");
    CHECK(refused([&] { ClientMods mods(client); }) && refused([&] { ClientMods mods(dir.path()); }));
}

// A package with files: made, read, installed and taken out through the window
static void test_package_files() {
    QTemporaryDir dir;
    auto put = [&](const QString& path, const QByteArray& bytes) {
        QDir().mkpath(QFileInfo(dir.filePath(path)).path());
        QFile f(dir.filePath(path));
        CHECK(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
    };
    auto get = [&](const QString& path) {
        QFile f(dir.filePath(path));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)");
    };
    put("client/res/mesh/old.nif", "old");
    put("client/res/mesh/mine/hat.nif", "my hat");
    put("client/res/textures/ui/mine.dds", "my icon");
    put("client/res/physics/mine.hkx", "my physics");
    const std::string now = dir.filePath("client/res/cd.sqlite").toStdString(), before = dir.filePath("before.sqlite").toStdString();
    DbManager db;
    db.open(now);
    db.exec("CREATE TABLE Objects (id INT32, name TEXT4); CREATE TABLE RenderComponent (id INT32, render_asset TEXT4, icon_asset TEXT4); INSERT INTO RenderComponent VALUES (1,'mesh\\old.nif',NULL);"
            "CREATE TABLE PhysicsComponent (id INT32, physics_asset TEXT4); CREATE TABLE ScriptComponent (id INT32, script_name TEXT4, client_script_name TEXT4);");
    db.copy_to(before);
    db.exec("INSERT INTO RenderComponent VALUES (2,'mesh\\\\mine\\hat.nif','..\\..\\textures\\ui\\mine.dds'),(3,'mesh\\OLD.nif','not_there.dds'); INSERT INTO PhysicsComponent VALUES (1,'mine.hkx');");
    ModPackage package = make_package(before, now, {}, {});
    package.name = "Hat";
    package.version = "1";
    {
        DbManager old;
        old.open(before, false);
        auto [named, used] = files_named(package, old, dir.filePath("client/res"));
        named.sort();
        CHECK((named == QStringList{"res/mesh/mine/hat.nif", "res/physics/mine.hkx", "res/textures/ui/mine.dds"}) && used.isEmpty());
    }
    const QString path = dir.filePath("hat.cdpackage"), res = dir.filePath("client/res/");
    write_package_file(path, package, {{"res/mesh/mine/hat.nif", res + "mesh/mine/hat.nif"}, {"res/mesh/old.nif", res + "mesh/mine/hat.nif"}});
    const ModPackage read = read_package_file(path);
    CHECK(ZipReader::is_zip(path) && read.name == "Hat" && read.rows.size() == package.rows.size() && read.files.size() == 2 && read.refused.isEmpty());
    write_package_file(dir.filePath("plain.cdpackage"), package, {});
    CHECK(!ZipReader::is_zip(dir.filePath("plain.cdpackage")) && read_package_file(dir.filePath("plain.cdpackage")).files.empty());
    bool refused = false;
    try { write_package_file(dir.filePath("bad.cdpackage"), package, {{"res/../boot.cfg", path}}); } catch (const DbError&) { refused = true; }
    CHECK(refused && !QFileInfo::exists(dir.filePath("bad.cdpackage")) && !QFileInfo::exists(dir.filePath("bad.cdpackage.part")));
    {   // Made by others: what may not go into a client is left out, and said
        ZipWriter zip(dir.filePath("odd.cdpackage"));
        zip.add("package.json", write_package(package));
        zip.add("res/mesh/new.nif", "n");
        zip.add("res/../../evil.sh", "x");
        zip.add("res/run.exe", "x");
        zip.finish();
        const ModPackage odd = read_package_file(dir.filePath("odd.cdpackage"));
        CHECK(odd.files.size() == 1 && odd.refused.size() == 2);
    }

    // Into another client
    put("other/res/mesh/old.nif", "old");
    put("other/res/textures/x", "");
    const std::string there = dir.filePath("other/res/cd.sqlite").toStdString();
    db.copy_to(there);
    DbManager target;
    target.open(there);
    QUndoStack target_undo;
    Editor target_editor(target, &target_undo);
    ModsPanel panel(target_editor);
    QStringList said;
    QObject::connect(&panel, &ModsPanel::failed, [&](const QString& m) { said << m; });
    CHECK(QFileInfo(panel.client()) == QFileInfo(dir.filePath("other")) && panel.install(path, false) && said.isEmpty());
    CHECK(panel.tree()->topLevelItemCount() == 1 && panel.tree()->topLevelItem(0)->childCount() == 2 && get("other/res/mesh/old.nif") == "my hat" && get("other/res/mesh/mine/hat.nif") == "my hat");
    CHECK(!panel.install(dir.filePath("plain.cdpackage"), false) && said.size() == 1);
    put("other/res/mesh/mine/hat.nif", "changed");
    panel.reload();
    CHECK(panel.tree()->topLevelItem(0)->child(0)->text(3) == "changed since");
    CHECK(panel.install(dir.filePath("odd.cdpackage"), false) && panel.tree()->topLevelItemCount() == 1);  // of the same name: instead of the first
    CHECK(get("other/res/mesh/old.nif") == "old" && get("other/res/mesh/new.nif") == "n" && !QFileInfo::exists(dir.filePath("evil.sh")));
    CHECK(panel.remove(panel.tree()->topLevelItem(0)->data(0, Qt::UserRole).toString(), false) && panel.tree()->topLevelItemCount() == 0 && !QFileInfo::exists(dir.filePath("other/res/mesh/new.nif")));
}

// Runs a migration the way the server does; returns the errors it would only log.
static int run_as_server(DbManager& db, const QByteArray& sql) {
    int errors = 0;
    QByteArray joined;
    for (const QByteArray& line : sql.split('\n')) joined += line;
    for (const QByteArray& statement : joined.split(';')) {
        if (statement.isEmpty()) continue;
        try {
            db.exec(statement.toStdString());
        } catch (const DbError&) { ++errors; }
    }
    return errors;
}

static void test_migration() {
    QTemporaryDir dir;
    auto file = [&](const char* name) { return dir.filePath(name).toStdString(); };
    {
        DbManager db;
        db.open(file("base"));
        db.exec("CREATE TABLE Objects (id INT32, name TEXT4, scale REAL); INSERT INTO Objects VALUES (1,'one',0.10000000149011612),(2,'two',1),(3,NULL,NULL);"
                "CREATE TABLE Free (a INT32, b TEXT4); INSERT INTO Free VALUES (1,'x'),(1,'y; z'),(2,NULL);");
        for (const char* to : {"mod", "server"}) db.copy_to(file(to));
    }
    {
        DbManager db;
        db.open(file("mod"));
        db.exec("UPDATE Objects SET name='it''s; -- a \"test\"' || char(10) || 'two; ' || char(13,10), scale=0.5 WHERE id=1; DELETE FROM Objects WHERE id=2;"
                "INSERT INTO Objects VALUES (4,'\xC3\xBC;',2),(5,'',NULL),(6,';',-3e-9); DELETE FROM Free WHERE b='y; z' OR b IS NULL; INSERT INTO Free VALUES (1,'w');");
    }
    const ModPackage package = make_package(file("base"), file("mod"), {}, {});
    const QByteArray sql = write_migration(package);
    DbManager server;
    server.open(file("server"));
    auto same = [&] {
        // Floats as the game has them
        const char* rows = "SELECT group_concat(r, '|') FROM (SELECT id || ':' || COALESCE(hex(name),'NULL') || ':' || COALESCE(printf('%.6g',scale),'NULL') AS r FROM Objects"
                           " UNION ALL SELECT a || ':' || COALESCE(hex(b),'NULL') FROM Free ORDER BY 1);";
        DbManager mod;
        mod.open(file("mod"), false);
        return server.first(rows).toString() == mod.first(rows).toString();
    };
    CHECK(run_as_server(server, sql) == 0 && same());
    CHECK(run_as_server(server, sql) == 0 && same());  // it had them already

    // The file's name decides whether it is run
    auto touch = [&](const char* name) { QFile f(dir.filePath(name)); CHECK(f.open(QIODevice::WriteOnly)); };
    CHECK(next_migration(dir.path()) == 1000);
    touch("7_old.sql");
    touch("1000_mine.sql");
    CHECK(next_migration(dir.path()) == 1001);
    CHECK(migration_problem(dir.filePath("1001_x.sql")).isEmpty() && migration_problem(dir.filePath("1000_mine.sql")).isEmpty());
    CHECK(!migration_problem(dir.filePath("1000_other.sql")).isEmpty() && !migration_problem(dir.filePath("mine.sql")).isEmpty() && !migration_problem(dir.filePath("12.sql")).isEmpty());
}

// What is missing, on a database that was broken on purpose
static void test_missing(const char* path, const char* res) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("m.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    CHECK(normal_path("..\\\\..\\textures\\\\UI\\x.DDS") == "textures/ui/x.dds");
    if (res) {  // settings of its own
        QCoreApplication::setOrganizationName("tests");
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
        remember_res_folder(res);
    }
    DbManager db;
    db.open(copy);
    Names names(db);
    auto fresh = [](const ListRows& list) {
        std::vector<std::vector<QVariant>> out;
        for (const auto& row : list.rows)
            if (row.back().toString() == "since your edits") out.push_back(row);
        return out;
    };
    // Without a backup nothing is called new
    CHECK(find_unobtainable(db, names).note.contains("no backup") && fresh(find_unobtainable(db, names)).empty());
    db.copy_to(DbManager::backup_path(copy));
    CHECK(fresh(find_unobtainable(db, names)).empty() && fresh(find_empty_shops(db, names)).empty());

    // Almost every shop of the game sells something, Kammy Kazei for one
    const ListRows closed = find_empty_shops(db, names);
    std::printf("  %zu shops without goods\n", closed.rows.size());
    CHECK(closed.rows.size() < 10 && std::none_of(closed.rows.begin(), closed.rows.end(), [](const auto& row) { return row[0].toLongLong() == 2419; }));

    // The two ways to find out whether something gives an item agree
    const auto given = obtainable(db);
    std::vector<qlonglong> items;
    db.query("SELECT DISTINCT id FROM ComponentsRegistry WHERE component_type=11 ORDER BY id;", [&](sqlite3_stmt* s) { items.push_back(sqlite3_column_int64(s, 0)); });
    int differ = 0;
    for (size_t i = 0; i < items.size(); i += 97) differ += item_sources(db, items[i]).empty() == given.contains(items[i]);
    CHECK(differ == 0 && items.size() > 5000);

    // Only mission 308 gives the Thinking Hat; a new shop with an empty matrix; an item with a wrong model
    db.exec("UPDATE Missions SET reward_item1=-1 WHERE id=308 AND reward_item1=6086; UPDATE Missions SET reward_item2=-1 WHERE id=308 AND reward_item2=6086;"
            "UPDATE Missions SET reward_item3=-1 WHERE id=308 AND reward_item3=6086; UPDATE Missions SET reward_item4=-1 WHERE id=308 AND reward_item4=6086;"
            "INSERT INTO VendorComponent (id, LootMatrixIndex) VALUES (99999, 999999); INSERT INTO ComponentsRegistry VALUES (6086, 16, 99999);"
            "INSERT INTO RenderComponent (id, render_asset) VALUES (999999, 'mesh\\no\\such.nif'); UPDATE ComponentsRegistry SET component_id=999999 WHERE id=6086 AND component_type=2;");
    const auto lost = fresh(find_unobtainable(db, names)), shops = fresh(find_empty_shops(db, names));
    CHECK(lost.size() == 1 && lost[0][0].toLongLong() == 6086 && shops.size() == 1 && shops[0][0].toLongLong() == 6086);
    if (res) {
        const ListRows files = find_missing_files(db, names);
        const auto wrong = fresh(files);
        CHECK(wrong.size() == 1 && wrong[0][0].toLongLong() == 6086 && files.rows.front() == wrong[0]);
        std::printf("  %zu files and %zu icons are not there\n", files.rows.size(), find_missing_icons(db, names).rows.size());
    }

    const QString text = dir.filePath("locale.xml");
    {
        QFile out(text);
        CHECK(out.open(QIODevice::WriteOnly));
        out.write("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<localization version=\"1.200000\">\n    <locales count=\"2\">\n        <locale>en_US</locale>\n        <locale>de_DE</locale>\n"
                  "    </locales>\n    <phrases count=\"2\">\n        <phrase id=\"A\">\n            <translation locale=\"en_US\">a</translation>\n            <translation locale=\"de_DE\">a</translation>\n        </phrase>\n"
                  "        <phrase id=\"Objects_6086_name\">\n            <translation locale=\"en_US\">Hat</translation>\n        </phrase>\n    </phrases>\n</localization>\n");
    }
    names.locale().load(text);
    CHECK(find_missing_texts(db, names).rows.size() == 1);
    names.locale().set("A", "de_DE", QString());
    names.locale().save();
    const auto untranslated = fresh(find_missing_texts(db, names));
    CHECK(untranslated.size() == 1 && untranslated[0][0] == "A" && untranslated[0][1] == "de_DE");
    names.locale().set("Objects_6086_name", "en_US", QString());
    const auto nameless = fresh(find_nameless(db, names));
    CHECK(nameless.size() == 1 && nameless[0][1].toLongLong() == 6086);
}

// Real databases: the open one and another client's
static void test_merge_real(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("open.sqlite").toStdString(), other = dir.filePath("other.sqlite").toStdString(), before = dir.filePath("before.sqlite").toStdString();
    for (const std::string& to : {copy, other, before}) {
        CHECK(QFile::copy(path, QString::fromStdString(to)));
        QFile::setPermissions(QString::fromStdString(to), QFile::ReadOwner | QFile::WriteOwner);
    }
    DbManager db;
    db.open(copy);
    MergePlan plan = plan_merge(db, before, {{"other", other}});
    CHECK(plan.items.empty() && plan.clashes.empty());
    for (const QString& n : plan.notes) std::printf("  %s\n", qPrintable(n));
    {
        DbManager changed;
        changed.open(other);
        changed.exec("UPDATE Missions SET reward_currency=reward_currency+1; DELETE FROM LootTable WHERE LootTableIndex=(SELECT MIN(LootTableIndex) FROM LootTable);"
                     "UPDATE BehaviorParameter SET value=value+1 WHERE behaviorID < 2000; INSERT INTO ComponentsRegistry (id, component_type, component_id) VALUES (999999, 7, 1);");
    }
    plan = plan_merge(db, before, {{"other", other}});
    CHECK(!plan.items.empty() && std::none_of(plan.items.begin(), plan.items.end(), [](const MergeItem& i) { return i.conflict; }));
    QUndoStack undo;
    Editor editor(db, &undo);
    int rows = 0;
    CHECK(editor.run("Merge", [&](Batch& b) { rows = apply_merge(b, plan); }));
    std::printf("  merged %d rows\n", rows);
    CHECK(compare(db, other).empty());
    undo.undo();
    CHECK(compare(db, before).empty());
    // And as a package
    const ModPackage package = read_package(write_package(make_package(before, other, {}, {})));
    CHECK(!package.empty());
    {   // As the server has it: with the same text, in its own file
        const std::string server = dir.filePath("server.sqlite").toStdString();
        DbManager old;
        old.open(before);
        old.copy_to(server);
        old.close();
        DbManager db_server;
        db_server.open(server);
        db_server.begin();
        CHECK(run_as_server(db_server, write_migration(package)) == 0);
        db_server.commit();
        CHECK(plan_merge(db_server, "", {{"mod", other}}).items.empty());
    }
    const Unpacked u = unpack(db, nullptr, {package}, dir.path());
    plan = plan_merge(db, u.base, u.sources);
    CHECK(editor.run("Merge", [&](Batch& b) { apply_merge(b, plan); }) && compare(db, other).empty());
}

static void test_locale() {
    QTemporaryDir dir;
    const QString path = dir.filePath("locale.xml");
    const QByteArray original =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<localization version=\"1.200000\">\n    <locales count=\"2\">\n"
        "        <locale>en_US</locale>\n        <locale>de_DE</locale>\n    </locales>\n    <phrases count=\"2\">\n"
        "        <phrase id=\"Objects_1_name\">\n            <translation locale=\"en_US\">A &amp; &apos;b&apos;</translation>\n"
        "            <translation locale=\"de_DE\">\xC3\x84</translation>\n        </phrase>\n"
        "        <phrase id=\"UI_X\">\n            <translation locale=\"de_DE\">nur</translation>\n        </phrase>\n"
        "    </phrases>\n    <fonts count=\"1\">\n        <phrase id=\"FONT\">\n            <translation locale=\"en_US\">F</translation>\n"
        "        </phrase>\n    </fonts>\n</localization>\n";
    auto read = [&](const QString& p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
    { QFile f(path); CHECK(f.open(QIODevice::WriteOnly)); f.write(original); }
    DbManager db;
    db.open(":memory:");
    db.exec("CREATE TABLE T (id INT32); INSERT INTO T VALUES (1);");
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    editor.set_locale(&names.locale());
    names.locale().load(path);
    CHECK(names.phrase("Objects_1_name") == "A & 'b'");
    CHECK(names.locale().text("Objects_1_name", "de_DE") == QString::fromUtf8("\xC3\x84"));
    CHECK(names.phrase("UI_X").isNull());

    CHECK(editor.set_text("Objects_1_name", "en_US", "x < \"y\"\nz"));
    CHECK(editor.set_text("UI_X", "en_US", "both"));
    CHECK(editor.set_text("Objects_2_name", "de_DE", "neu"));
    CHECK(editor.set_text("Objects_1_name", "de_DE", QString()));
    LocaleFile again;
    again.load(path);
    CHECK(again.text("Objects_1_name") == "x < \"y\"\nz");
    CHECK(again.text("Objects_1_name", "de_DE").isNull());
    CHECK(again.text("UI_X") == "both" && again.text("UI_X", "de_DE") == "nur");
    CHECK(again.text("Objects_2_name", "de_DE") == "neu");
    const QByteArray now = read(path);
    CHECK(now.contains("<phrases count=\"3\">"));
    CHECK(now.indexOf("both") < now.indexOf("nur"));
    CHECK(read(dir.filePath("locale.before-edits.xml")) == original);
    // A step that fails changes neither
    CHECK(!editor.run("half", [](Batch& b) { b.set_text("UI_X", "en_US", "lost"); b.set("T", 99, "id", 5); }));
    CHECK(read(path) == now && names.phrase("UI_X") == "both");
    while (undo.canUndo()) undo.undo();
    CHECK(read(path) == original);
}

static void test_encodings() {
    QTemporaryDir dir;
    for (const char* bytes : {"c398", "d8"}) {  // Ø in UTF-8 and in Windows-1252
        const std::string path = dir.filePath(bytes).toStdString();
        {
            DbManager db;
            db.open(path);
            db.exec(std::string("CREATE TABLE Objects (id INT32, name TEXT4); INSERT INTO Objects VALUES (1, CAST(x'41") + bytes + "' AS TEXT));");
        }
        DbManager db;
        db.open(path);
        QUndoStack undo;
        Editor editor(db, &undo);
        Names names(db);
        TableModel model(editor, names);
        model.load("Objects");
        const QString shown = model.data(model.index(0, 1)).toString();
        CHECK(shown == QString::fromUtf8("A\xC3\x98"));
        CHECK(model.setData(model.index(0, 1), QString::fromUtf8("\xC3\x98 it\xE2\x80\x99s")));
        const bool old = QByteArray(bytes) == "d8";
        CHECK(one(db, "SELECT hex(name) FROM Objects") == (old ? "D82069749273" : "C398206974E2809973"));
        undo.undo();
        CHECK(one(db, "SELECT lower(hex(name)) FROM Objects") == QString("41") + bytes);
        CHECK(model.setData(model.index(0, 1), QString::fromUtf8("\xE6\xBC\xA2")) != old);  // 漢 fits only UTF-8
        CHECK(one(db, "SELECT count(*) FROM Objects WHERE name IS NOT NULL") == "1");
    }
}

static void test_relations() {
    DbManager db;
    db.open(":memory:");
    db.exec("CREATE TABLE \"P\"\n(\n    [id] INT32,\n    [x] INT32);"
            "CREATE TABLE \"Q\"\n(\n    [key] INT32);"
            "CREATE TABLE \"C\"\n(\n    [id] INT32,\n    [key] INT32);"
            "CREATE INDEX c_key ON C(key);"
            "INSERT INTO P VALUES (1,0),(2,0); INSERT INTO Q VALUES (5);"
            "INSERT INTO C VALUES (1,5),(9,5),(2,NULL); DELETE FROM C WHERE id=1; INSERT INTO C VALUES (1,5);");
    const QVariant rows = one(db, "SELECT group_concat(rowid||':'||id||':'||coalesce(key,'-')) FROM C");
    SchemaPatcher patcher(db);
    patcher.init();
    const FkRelationship to_p{"FK_C_P", "P", "C", "id", "id"}, to_q{"FK_C_Q", "Q", "C", "key", "key"};
    patcher.register_patch("FK_C_P", "", fk_patch_sql(to_p, db));
    PatchResult r = patcher.apply_patch("FK_C_P");
    CHECK(r.success);
    CHECK(r.new_violations == 1);  // the row with id 9
    patcher.register_patch("FK_C_Q", "", fk_patch_sql(to_q, db));
    r = patcher.apply_patch("FK_C_Q");
    CHECK(r.success);
    CHECK(r.new_violations == 0);
    CHECK(fk_patch_sql(to_p, db).empty());
    CHECK(fk_patch_sql(to_q, db).empty());
    CHECK(one(db, "SELECT group_concat(rowid||':'||id||':'||coalesce(key,'-')) FROM C") == rows);
    CHECK(one(db, "SELECT count(*) FROM sqlite_master WHERE name='c_key'") == "1");
    CHECK(one(db, "PRAGMA foreign_keys") == "1");

    auto refused = [&](const char* sql) {
        try { db.exec(sql); return false; } catch (const DbError&) { return true; }
    };
    CHECK(refused("INSERT INTO C VALUES (77, 5);"));
    CHECK(refused("INSERT INTO C VALUES (1, 6);"));
    CHECK(refused("DELETE FROM Q;"));
    CHECK(!refused("INSERT INTO C VALUES (2, 5);"));

    // A patch that fails changes nothing.
    patcher.register_patch("bad", "", "CREATE TABLE half (a); SELECT nothing FROM nowhere;");
    CHECK(!patcher.apply_patch("bad").success);
    CHECK(one(db, "SELECT count(*) FROM sqlite_master WHERE name='half'") == "0");
    CHECK(one(db, "PRAGMA foreign_keys") == "1");
}

// What the columns are: src/core/columns.json
static void test_column_help() {
    CHECK(column_help().size() > 150 && help_of("Objects") && !help_of("Nothing") && !help_of("Objects", "nothing"));
    for (const auto& [table, t] : column_help()) {
        CHECK(!t.about.isEmpty() && !t.columns.empty());
        for (const auto& [column, c] : t.columns) {
            CHECK(!c.about.isEmpty() && !c.source.isEmpty());
            CHECK(QStringList({"client", "server", "both", "nothing"}).contains(c.used));
            CHECK(QStringList({"code", "data", "server", "guess"}).contains(c.sure));
            const QStringList refers = c.refers.split('.');
            CHECK(c.refers.isEmpty() || (refers.size() == 2 && help_of(refers[0].toStdString(), refers[1].toStdString())));
        }
    }
    CHECK(value_meaning("Rewards", "RewardType", 9) == "run speed");
    CHECK(value_meaning("Rewards", "RewardType", 10).isEmpty() && value_meaning("Rewards", "RewardType", QVariant()).isEmpty());
    CHECK(value_meaning("PropertyTemplate", "durationType", 6.0) == "calendar months" && value_meaning("PropertyTemplate", "durationType", 6.5).isEmpty());
    CHECK(value_meaning("Missions", "HUDStates", "4,5").contains("; ") && value_meaning("Objects", "id", 1).isEmpty());
    CHECK(help_text("VehiclePhysics", "fMass").contains("<b>fMass</b>") && help_text("Objects", "nothing").isEmpty());
    CHECK(help_text("BaseCombatAIComponent", "combatStartDelay").contains("Unit: seconds"));
    // A guess says so
    CHECK(help_text("Objects", "HQ_valid").contains("Guess: ") && about_text(*help_of("Objects", "HQ_valid")).startsWith("Guess: "));
    CHECK(!help_text("Objects", "id").contains("uess") && about_text(*help_of("Objects", "id")) == help_of("Objects", "id")->about);
    // No list may fill the screen
    CHECK(help_text("SkillBehavior", "cooldowngroup").count("<br>") < 25);
}

// Every table and column has an explanation, and the table view shows it.
static void test_column_help_real(const QString& path) {
    DbManager db;
    db.open(path.toStdString());
    int columns = 0;
    for (const std::string& table : db.table_names()) {
        if (table.starts_with("_") || table.starts_with("sqlite_")) continue;
        CHECK(help_of(table));
        for (const std::string& column : db.column_names(table)) {
            ++columns;
            CHECK(help_of(table, column));
        }
    }
    CHECK(columns > 1200);

    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    TableModel model(editor, names);
    model.load("BaseCombatAIComponent");
    int c = 0;
    while (model.column(c) != "behaviorType") ++c;
    CHECK(model.headerData(c, Qt::Horizontal, Qt::ToolTipRole).toString().contains("turret"));
    CHECK(model.data(model.index(0, c), Qt::ToolTipRole).toString() == value_meaning("BaseCombatAIComponent", "behaviorType", model.value(model.index(0, c))));

    RecordPanel panel(editor, names);
    panel.show_record("Objects", 6351);  // a Stromling
    const auto* tree = panel.findChild<QTreeWidget*>("columns");
    CHECK(tree && tree->columnCount() == 4);
    if (!tree) return;
    const auto found = tree->findItems("death_behavior", Qt::MatchExactly | Qt::MatchRecursive, 0);
    CHECK(!found.isEmpty() && !found.first()->text(2).isEmpty() && found.first()->text(3) == help_of("DestructibleComponent", "death_behavior")->about);
    const auto guess = tree->findItems("HQ_valid", Qt::MatchExactly | Qt::MatchRecursive, 0);
    CHECK(!guess.isEmpty() && guess.first()->text(3).startsWith("Guess: ") && guess.first()->toolTip(3).contains("Guess: "));
}

static void test_real(const QString& path) {
    QTemporaryDir dir;
    const QString copy = dir.filePath("copy.sqlite");
    CHECK(QFile::copy(path, copy));
    QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy.toStdString());
    auto contents = [&] {
        std::vector<QString> all;
        for (const auto& t : db.table_names()) {
            if (t.starts_with("_") || t.starts_with("sqlite_")) continue;
            db.query("SELECT rowid, * FROM " + DbManager::quoted(t), [&](sqlite3_stmt* s) {
                QString row = QString::fromStdString(t);
                for (int i = 0; i < sqlite3_column_count(s); ++i) {
                    const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(s, i));
                    row += '|' + QString::number(sqlite3_column_type(s, i)) + (text ? QString::fromUtf8(text) : QString());
                }
                all.push_back(row);
            });
        }
        return all;
    };
    const auto before = contents();
    db.exec("DROP TABLE IF EXISTS _schema_patches; DROP TABLE IF EXISTS _patch_log;");
    SchemaPatcher patcher(db);
    patcher.init();
    for (const auto& fk : decode_sysdiagrams(db).fks)
        if (fk.column.empty()) std::printf("no columns: %s (%s -> %s)\n", fk.fk_name.c_str(), fk.child.c_str(), fk.parent.c_str());
    register_fk_patches(db, patcher);
    int ok = 0;
    for (const auto& r : patcher.apply_all([&] { register_fk_patches(db, patcher); })) {
        ok += r.success;
        if (!r.success || r.new_violations)
            std::printf("%s: %s %zu\n", r.name.c_str(), r.success ? "existing bad rows:" : r.error.c_str(), r.new_violations);
    }
    std::printf("%d relations added, %d left to add\n", ok, register_fk_patches(db, patcher));
    CHECK(contents() == before);
}

// The loot tabs, on a copy of a real database.
static void test_loot(const QString& path) {
    QTemporaryDir dir;
    const QString copy = dir.filePath("copy.sqlite");
    CHECK(QFile::copy(path, copy));
    QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy.toStdString());
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);

    LootPanel loot(editor, names);
    loot.reload();
    auto* matrices = loot.findChild<QTreeWidget*>();
    const auto tables = loot.findChildren<QTableWidget*>();
    CHECK(matrices->topLevelItemCount() == one(db, "SELECT count(*) FROM LootMatrixIndex").toInt());
    int unused = 0;
    for (int i = 0; i < matrices->topLevelItemCount(); ++i) unused += matrices->topLevelItem(i)->text(1).isEmpty();
    std::printf("%d of %d loot matrices are not used\n", unused, matrices->topLevelItemCount());

    QTableWidget *rows = nullptr, *items = nullptr;
    for (auto* t : tables) {
        if (t->columnCount() == 6) rows = t;
        if (t->columnCount() == 4) items = t;
    }
    matrices->setCurrentItem(matrices->topLevelItem(0));
    CHECK(rows->rowCount() > 0);
    rows->setCurrentCell(0, 0);
    CHECK(items->rowCount() > 0);
    const QString rowid = rows->item(0, 0)->data(Qt::UserRole).toString();
    const std::string where = " FROM LootMatrix WHERE rowid=" + rowid.toStdString();
    rows->item(0, 0)->setText("12345");
    CHECK(one(db, "SELECT LootTableIndex" + where) == "12345");
    rows->item(0, 2)->setText("0.25");  // the row is still found after its index changed
    CHECK(one(db, "SELECT percent" + where) == "0.25");
    rows->item(0, 3)->setText("x");
    QApplication::processEvents();
    auto edited = [&] {  // the rows are in the order of their LootTableIndex, so it has moved
        for (int r = 0; r < rows->rowCount(); ++r)
            if (rows->item(r, 0)->data(Qt::UserRole).toString() == rowid) return r;
        return -1;
    };
    CHECK(edited() >= 0);
    CHECK(rows->item(edited(), 3)->text() == one(db, "SELECT minToDrop" + where).toString());
    CHECK(rows->currentRow() == edited());

    while (undo.canUndo()) undo.undo();
    QApplication::processEvents();
    CHECK(rows->item(edited(), 0)->text() != "12345");
    CHECK(rows->item(edited(), 0)->text() == one(db, "SELECT LootTableIndex" + where).toString());

    ObjectLootPanel objects(editor);
    objects.reload();
    auto* list = objects.findChild<QTreeWidget*>();
    auto spins = objects.findChildren<QSpinBox*>();
    QTreeWidgetItem* none = nullptr;
    for (int i = 0; i < list->topLevelItemCount() && !none; ++i) {
        auto* item = list->topLevelItem(i);
        if (item->data(0, Qt::UserRole + 1) != "Destructible") continue;
        const auto id = item->data(0, Qt::UserRole).toString().toStdString();
        if (one(db, "SELECT LootMatrixIndex IS NULL AND CurrencyIndex IS NULL FROM DestructibleComponent WHERE id=" + id) == "1") none = item;
    }
    CHECK(none);
    list->setCurrentItem(none);
    const std::string id = none->data(0, Qt::UserRole).toString().toStdString();
    auto save = [&] {
        for (auto* b : objects.findChildren<QPushButton*>())
            if (b->text() == "Save") b->click();
    };
    save();
    CHECK(!one(db, "SELECT LootMatrixIndex FROM DestructibleComponent WHERE id=" + id).isValid());
    for (auto* s : spins)
        if (s->toolTip().startsWith("LootMatrixIndex")) s->setValue(29);
    save();
    CHECK(one(db, "SELECT LootMatrixIndex FROM DestructibleComponent WHERE id=" + id) == "29");
    CHECK(!one(db, "SELECT CurrencyIndex FROM DestructibleComponent WHERE id=" + id).isValid());

    VendorPanel vendors(editor);
    vendors.reload();
    auto* vlist = vendors.findChild<QTreeWidget*>();
    vlist->setCurrentItem(vlist->topLevelItem(0));
    const std::string vendor = " FROM VendorComponent WHERE id=" + vlist->topLevelItem(0)->data(0, Qt::UserRole).toString().toStdString();
    const std::string all = "SELECT LootMatrixIndex||'|'||buyScalar||'|'||coalesce(sellScalar,'-')||'|'||coalesce(refreshTimeSeconds,'-')";
    const QVariant before = one(db, all + vendor);
    for (auto* b : vendors.findChildren<QPushButton*>())
        if (b->text().startsWith("Save")) b->click();
    CHECK(one(db, all + vendor) == before);
}

// Objects and missions, .fdb export and the checks, on a copy of a real database.
static void test_records(const QString& path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("copy.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    for (const char* own : {"_schema_patches", "_patch_log"}) db.exec(std::string("DROP TABLE IF EXISTS ") + own + ";");
    const std::string original = dir.filePath("original.sqlite").toStdString();
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);

    RecordPanel panel(editor, names);
    auto* tree = panel.findChild<QTreeWidget*>();
    panel.show_record("Objects", 1727);
    CHECK(panel.current() == 1727);
    CHECK(tree->topLevelItemCount() > 3);
    const int components = one(db, "SELECT count(*) FROM ComponentsRegistry WHERE id=1727").toInt();
    const qlonglong copy_id = panel.free_key();
    CHECK(copy_id < 100000);
    CHECK(panel.duplicate(copy_id, true));
    QApplication::processEvents();
    CHECK(panel.current() == copy_id);
    const std::string id = std::to_string(copy_id);
    CHECK(one(db, "SELECT count(*) FROM ComponentsRegistry WHERE id=" + id).toInt() == components);
    CHECK(one(db, "SELECT count(*) FROM ComponentsRegistry a JOIN ComponentsRegistry b ON a.component_type=b.component_type AND "
                  "a.component_id=b.component_id AND a.component_id>0 WHERE a.id=1727 AND b.component_type IN (2,3,7) AND b.id=" + id) == "0");
    CHECK(one(db, "SELECT count(*) FROM ObjectSkills WHERE objectTemplate=" + id) == one(db, "SELECT count(*) FROM ObjectSkills WHERE objectTemplate=1727"));
    CHECK(!panel.duplicate(1727, false));  // in use
    CHECK(panel.add_component(53));
    CHECK(one(db, "SELECT count(*) FROM PackageComponent p JOIN ComponentsRegistry r ON r.component_id=p.id AND component_type=53 WHERE r.id=" + id) == "1");
    CHECK(!compare(db, original).empty());
    while (undo.canUndo()) undo.undo();
    CHECK(compare(db, original).empty());

    const QString mission = one(db, "SELECT id FROM MissionTasks GROUP BY id HAVING count(*)>1 LIMIT 1").toString();
    panel.show_record("Missions", mission.toLongLong());
    const qlonglong new_mission = panel.free_key();
    CHECK(panel.duplicate(new_mission, false));
    CHECK(one(db, "SELECT count(*) FROM MissionTasks WHERE id=" + std::to_string(new_mission)).toInt() > 1);
    CHECK(one(db, "SELECT count(*)-count(DISTINCT uid) FROM MissionTasks") == one(db, "SELECT 0"));

    // The mission's form
    FormPanel* form = panel.form();
    const qlonglong plain = one(db, "SELECT id FROM Objects WHERE id NOT IN (SELECT id FROM ComponentsRegistry WHERE component_type IN (7,11)) LIMIT 1").toLongLong();
    CHECK(form->can_show("Missions", new_mission) && plain > 0 && !form->can_show("Objects", plain));
    CHECK(form->can_show("Objects", 1));  // the player can be smashed
    const int tasks = one(db, "SELECT count(*) FROM MissionTasks WHERE id=" + std::to_string(new_mission)).toInt();
    CHECK(form->add_task(11));
    CHECK(one(db, "SELECT count(*) FROM MissionTasks WHERE id=" + std::to_string(new_mission)).toInt() == tasks + 1);
    CHECK(form->add_giver(1727));  // has no mission component yet
    CHECK(form->add_giver(6008));  // has one
    CHECK(one(db, "SELECT count(DISTINCT r.id) FROM MissionNPCComponent n JOIN ComponentsRegistry r ON r.component_id=n.id AND r.component_type=73 "
                  "WHERE n.missionID=" + std::to_string(new_mission) + " AND r.id IN (1727,6008)") == "2");
    QApplication::processEvents();
    const auto edits = form->findChildren<QLineEdit*>();
    CHECK(edits.size() > 20);
    const int before_visits = undo.index();
    for (auto* e : edits) emit e->editingFinished();  // leaving a field as it is changes nothing
    CHECK(undo.index() == before_visits);

    // An item's
    panel.show_record("Objects", 1889);
    QApplication::processEvents();
    if (form->can_show("Objects", 1889)) {
        const QString had = one(db, "SELECT count(*) FROM ObjectSkills WHERE objectTemplate=1889").toString();
        CHECK(form->add_skill(1));
        CHECK(one(db, "SELECT count(*) FROM ObjectSkills WHERE objectTemplate=1889").toInt() == had.toInt() + 1);
    } else {
        std::printf("object 1889 is not an item here\n");
    }

    // The changes as SQL give the same database: run elsewhere, and imported here.
    const auto diffs = compare(db, original);
    const std::string sql = diff_sql(diffs);
    {
        DbManager other;
        other.open(original);
        other.exec(sql);
    }
    CHECK(compare(db, original).empty());
    const std::string done = dir.filePath("done.sqlite").toStdString();
    db.copy_to(done);
    while (undo.canUndo()) undo.undo();
    CHECK(!compare(db, done).empty());
    ReviewPanel import(editor, names);
    QFile file(dir.filePath("changes.sql"));
    CHECK(file.open(QIODevice::WriteOnly));
    file.write(sql.data(), static_cast<qint64>(sql.size()));
    file.close();
    CHECK(import.preview(file.fileName()));
    CHECK(!compare(db, done).empty());  // only looked at so far
    CHECK(import.apply());
    CHECK(compare(db, done).empty());
    undo.undo();
    CHECK(!compare(db, done).empty());

    // To .fdb and back: the same rows.
    const std::string fdb = dir.filePath("out.fdb").toStdString(), back = dir.filePath("back.sqlite").toStdString();
    try {
        write_fdb(db, fdb);
        fdb_to_sqlite(fdb, back);
        DbManager again;
        again.open(back);
        CHECK(one(again, "SELECT count(*) FROM sqlite_master WHERE name LIKE '\\_%' ESCAPE '\\'") == "0");
        for (const auto& t : db.table_names()) {
            if (t.starts_with("sqlite_") || t.starts_with("_")) continue;
            std::vector<std::string> a, b;
            auto read = [&](DbManager& d, std::vector<std::string>& out) {
                d.query("SELECT * FROM " + DbManager::quoted(t), [&](sqlite3_stmt* s) {
                    std::string row;
                    for (int i = 0; i < sqlite3_column_count(s); ++i) {
                        const QVariant v = d.value(s, i);
                        row += "|" + (v.isValid() ? DbManager::display(v) : "NULL").toStdString();
                    }
                    out.push_back(row);
                });
                std::sort(out.begin(), out.end());
            };
            read(db, a);
            read(again, b);
            if (a != b) {
                std::printf("%s differs after the .fdb round trip\n", t.c_str());
                ++failures;
            }
        }
        // For other tools: all text in UTF-8, nothing of ours in it, and still the same database
        const std::string copy = dir.filePath("for tools.sqlite").toStdString(), from_copy = dir.filePath("copy.fdb").toStdString();
        write_sqlite(db, copy);
        write_sqlite(db, copy);  // over the old one
        bool refused = false;
        try { write_sqlite(db, db.path()); } catch (const DbError&) { refused = true; }
        CHECK(refused);
        DbManager utf8;
        utf8.open(copy, false);
        CHECK(!utf8.is_1252() && db.is_1252());
        CHECK(one(utf8, "SELECT count(*) FROM sqlite_master WHERE name LIKE '\\_%' ESCAPE '\\' OR sql LIKE '%REFERENCES%'") == "0");
        write_fdb(utf8, from_copy);
        auto bytes = [](const std::string& path) { QFile f(QString::fromStdString(path)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        CHECK(bytes(from_copy).size() > 1000 && bytes(from_copy) == bytes(fdb));
    } catch (const DbError& e) {
        std::printf("fdb: %s\n", e.what());
        ++failures;
    }

    ReviewPanel review(editor, names);
    review.check_references();
    int problems = 0;
    for (int i = 0; i < review.tree()->topLevelItemCount(); ++i) {
        auto* top = review.tree()->topLevelItem(i);
        problems += top->childCount();
        std::printf("  %s\n", qPrintable(top->text(0)));
    }
    std::printf("%d broken references\n", problems);
    // The one just made comes first
    {
        const std::string backup = dir.filePath("checks.sqlite").toStdString();
        db.copy_to(backup);
        review.set_backup(backup);
        review.check_references();
        CHECK(!review.tree()->topLevelItem(0)->text(0).endsWith("new"));
        CHECK(editor.set("ObjectSkills", one(db, "SELECT max(rowid) FROM ObjectSkills").toLongLong(), "skillID", 7654321));
        review.check_references();
        auto* top = review.tree()->topLevelItem(0);
        CHECK(top->text(0).startsWith("ObjectSkills.skillID") && top->text(0).endsWith(", 1 new") && top->child(0)->text(1) == "7654321" && top->child(0)->text(0).endsWith("(new)"));
        CHECK(!review.tree()->topLevelItem(1)->text(0).endsWith("new"));
        undo.undo();
    }
}

static void test_chances() {
    auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
    // Half the draws are rarity 1, 30 % rarity 2, the rest 3, which no item has: then it is a 2.
    const auto c = draw_chances({1, 2, 1, 2}, {{1.0, 3}, {0.5, 1}, {0.8, 2}});
    CHECK(near(c[0], 0.25) && near(c[2], 0.25) && near(c[1], 0.25) && near(c[3], 0.25));
    CHECK(near(draw_chances({1}, {})[0], 1));    // without a rarity table everything is rarity 1
    CHECK(near(draw_chances({5}, {{1.0, 2}})[0], 0));  // only rarer items: nothing
    CHECK(draw_chances({}, {{1.0, 2}}).empty());
    CHECK(near(drop_chance(0.5, 1, 1, 0.5), 0.25));
    CHECK(near(drop_chance(1, 2, 2, 0.5), 0.75));
    CHECK(near(drop_chance(1, 0, 1, 1), 0.5));
    CHECK(near(drop_chance(1, 0, 0, 1), 0));
}

static void test_missions() {
    auto needs = [](const char* text) {
        QString out;
        for (const Prerequisite& p : prerequisites(text)) out += QString("%1:%2%3 ").arg(p.mission).arg(p.state).arg(p.optional ? "?" : "");
        return out.trimmed();
    };
    CHECK(needs("1203, (1691 | 1669)") == "1203:8 1691:8? 1669:8?");
    CHECK(needs("236:2") == "236:2");
    CHECK(needs("") == "");
    auto met = [](const char* text, std::set<qlonglong> done) { return prerequisites_met(text, [&](qlonglong m, int) { return done.contains(m); }); };
    CHECK(met("1|2,3", {2, 3}) && !met("1|2,3", {1}) && met("1,2|3", {3}));  // from left to right
    CHECK(met("!5", {}) && !met("!5", {5}) && met("(1|2)&(3|4)", {2, 3}) && !met("(1|2)&(3|4)", {1, 2}));

    DbManager db;
    db.open(":memory:");
    db.exec("CREATE TABLE Missions (id INT32, defined_type TEXT4, defined_subtype TEXT4, isMission INT_BOOL, offer_objectID INT32, target_objectID INT32, prereqMissionID TEXT4);"
            "CREATE TABLE MissionNPCComponent (id INT32, missionID INT32, offersMission INT_BOOL);"
            "CREATE TABLE ComponentsRegistry (id INT32, component_type INT32, component_id INT32); CREATE TABLE Objects (id INT32, name TEXT4, displayName TEXT4);"
            "INSERT INTO Objects VALUES (7, 'giver', NULL);"
            "INSERT INTO Missions VALUES (1,'a','',1,7,7,''), (2,'a','',1,7,7,'1'), (3,'a','',1,7,7,'4'), (4,'a','',1,7,7,'3'), (5,'a','',1,7,7,'99'),"
            " (6,'a','',1,7,7,'1|99'), (8,'a','',1,-1,8,NULL), (9,'a','',1,-1,-1,NULL);"
            "INSERT INTO MissionNPCComponent VALUES (70, 9, 1); INSERT INTO ComponentsRegistry VALUES (7, 73, 70);");
    Names names(db);
    const MissionGraph g = read_missions(db, names);
    std::map<qlonglong, QString> wrong;
    for (const MissionProblem& p : g.problems) wrong[p.mission] += p.text + ";";
    CHECK(!wrong.contains(1) && !wrong.contains(2) && !wrong.contains(9));
    CHECK(wrong[3].contains("waits for itself") && wrong[4].contains("waits for itself"));
    CHECK(wrong[5].contains("99, which is not there"));
    CHECK(g.missions.at(6).can_start && wrong[6].startsWith("Names a mission"));
    CHECK(wrong[8].contains("Nobody gives it") && wrong[8].contains("Object 8"));
    CHECK(g.missions.at(1).needed_by == std::vector<qlonglong>({2, 6}));
}

static void test_client_files() {
    QTemporaryDir dir;
    QDir at(dir.path());
    CHECK(at.mkpath("Res/Mesh/env") && at.mkpath("Res/textures/ui"));
    for (const char* name : {"Res/Mesh/env/A.nif", "Res/textures/ui/b.dds"}) {
        QFile f(at.filePath(name));
        CHECK(f.open(QIODevice::WriteOnly));
    }
    const QString res = at.filePath("Res");
    CHECK(is_res_folder(res) && !is_res_folder(dir.path()));
    // Where file names ignore case, it may come back as it was asked for.
    auto finds = [&](const char* path, const char* file) {
        const QString found = client_file(res, path);
        return QFileInfo(found).isFile() && found.endsWith(file, Qt::CaseInsensitive);
    };
    CHECK(finds("mesh\\\\env\\\\a.nif", "A.nif"));
    CHECK(finds("..\\..\\textures\\UI\\B.dds", "b.dds"));
    CHECK(client_file(res, "mesh\\env").isEmpty() && client_file(res, "mesh\\..\\..\\x").isEmpty() && client_file(res, "").isEmpty());
    CHECK(read_dds(at.filePath("Res/textures/ui/b.dds")).isNull());
}

static void test_lua() {
    auto line = [](const char* text) { const auto code = read_lua(text); return code.error ? code.error->line : 0; };
    // As luac 5.1 says
    CHECK(line("") == 0 && line("#!/usr/bin/lua\nx = 1") == 0 && line("local a <const> = 1") == 1 && line("goto x") == 1);
    CHECK(line("a.b['c'].d, e = f{1; 2, x = 3, [4] = 5}, -2 ^ 3 .. 'x' f'x':g[[y]]") == 0);
    CHECK(line("for i = 1, 2 do if i then break end end\nrepeat local x = 1 until x\nreturn") == 0);
    CHECK(line("function a.b:c(...) return ... end\nfunction f() return ... end") == 2);
    CHECK(line("f\n(1)") == 2 && line("f(\n1)") == 0 && line("break") == 1 && line("while x do return end x = 1") == 0 && line("while x do return x = 1 end") == 1);
    CHECK(line("--[[ a\nb ]] x = 1\n--[==[ ]] \n]==]\nx = = 2") == 5 && line("x = [[a\nb") == 2 && line("x = 'a\nb'") == 1 && line("x = 'a\\\nb' y = = 1") == 2);
    CHECK(line("x = 0x1F + 1e-3 + .5 + 3.") == 0 && line("x = 1x") == 1 && line("x = 1..2") == 1 && line("x = '\\300'") == 1 && line("x = [[ [[ ]]") == 1);
    CHECK(line("if x then\ny = 1\n") == 3 && line("f() = 1") == 1 && line("x") == 1 && line("(x).y = 1") == 0 && line("(x) = 1") == 1 && line("a.b:c = 1") == 1);
    CHECK(line(QByteArray("x = " + QByteArray("(").repeated(5000)).constData()) == 1);  // no crash
    CHECK(read_lua("if x then\ny = 1\n").error->text.contains("'if' of line 1"));

    const auto code = read_lua("require('a/b')\nTOP = 1\nfunction onUse(self, msg)\n  local t = msg.user:GetPosition{ id = 1, how = { no = 2 } }.pos\n  t = msg.user t.msg = 1\n  count = 2\nend\n"
                               "local function own() other = count end\nGAMEOBJ:GetTimer():AddTimerWithCancel(1, 'x', self)");
    CHECK(!code.error && code.requires_.size() == 1 && code.requires_[0].name == "a/b");
    CHECK(code.functions.size() == 2 && code.functions[0].global && code.functions[0].last == 7 && !code.functions[1].global);
    CHECK(code.fields.size() == 2 && code.fields[0].handler == "onUse" && code.fields[0].name == "user" && code.fields[1].line == 5);
    CHECK(code.calls.size() == 3 && code.calls[0].owner == "user" && code.calls[0].arguments == QStringList({"id", "how"}) && code.calls[0].results == QStringList("pos"));
    CHECK(code.calls[2].owner == "GetTimer()" && code.calls[2].name == "AddTimerWithCancel");
    int set = 0;
    for (const auto& g : code.globals) set += g.set;
    CHECK(set == 4);  // TOP, onUse, count, other

    // Bytes stay
    for (const char* bytes : {"", "\n", "a", "a\r\nb\nc\rd\r\r\n", "x = '\x80\x81\xA0\xFF'\n", "\xEF\xBB\xBFx = '\xC3\xBC'\r\n", "a\n\rb"}) {
        const ScriptText text{QByteArray(bytes)};
        CHECK(text.with(text.text()) == bytes);
        CHECK(text.with(text.text() + "x") == QByteArray(bytes) + "x");
    }
    const ScriptText mixed("one\r\ntwo\nthree\r\nfour\r\nfive");
    CHECK(mixed.text() == "one\ntwo\nthree\nfour\nfive");
    CHECK(mixed.with("one\ntwo\nnew\nthree\nfour\nfive") == "one\r\ntwo\nnew\r\nthree\r\nfour\r\nfive");
    CHECK(mixed.with("one\ntwo!\nfour\nfive\nsix") == "one\r\ntwo!\nfour\r\nfive\r\nsix");
    CHECK(mixed.with("two\nthree") == "two\nthree");
    CHECK(ScriptText("x\n").with(QString::fromUtf8("x \xE2\x82\xAC\n")) == "x \x80\n");
    try {
        ScriptText("x\n").with(QString::fromUtf8("x\n\xE4\xBD\xA0"));
        CHECK(false);
    } catch (const DbError& e) { CHECK(QString(e.what()).contains("line 2")); }
    CHECK(script_key("Scripts\\AI\\\\X.LUA ") == "scripts/ai/x.lua" && script_key("..\\..\\res\\scripts\\a.lua") == "scripts/a.lua" && script_key("scripts/a.txt").isEmpty());
}

static void test_scripts() {
    QTemporaryDir dir;
    auto put = [](const QString& path, const QByteArray& bytes) {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        CHECK(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
    };
    auto get = [](const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)");
    };
    const QString res = QDir(dir.path()).canonicalPath() + "/client/res", scripts = res + "/scripts/";
    QDir().mkpath(res + "/mesh");
    QDir().mkpath(res + "/textures");
    const QByteArray shipped = "require('o_mis')\r\nfunction onClientUse(self, msg)\r\n\tself:DisplayChatBubble{wsText = \"Hi\"}\n\tmsg.user:PlayAnimation{animationID = \"talk\"}\r\nend\r\n";
    put(scripts + "Client/npc.lua", shipped);
    put(scripts + "o_mis.lua", "SHARED = 1\nfunction onStartup(self)\n\tself:SetVar('a', self:GetVar('b'))\nend\nfunction onProximityUpdate(self, msg)\n\tif msg.status == 'ENTER' then GAMEOBJ:GetTimer():AddTimerWithCancel(1, 'x', self) end\nend\n");
    put(scripts + "ai/L_SERVER.lua", "function onUse(self, msg) end");
    put(scripts + "broken.lua", "function onUse(self, msg)\n");

    DbManager db;
    db.open((res + "/cdclient.sqlite").toStdString());
    db.exec("CREATE TABLE Objects (id INT32, name TEXT4, type TEXT4, description TEXT4, displayName TEXT4);"
            "INSERT INTO Objects (id, name) VALUES (1, 'one'), (2, 'two'), (3, 'three'), (4, 'four');"
            "CREATE TABLE ComponentsRegistry (id INT32, component_type INT32, component_id INT32);"
            "INSERT INTO ComponentsRegistry VALUES (1, 5, 10), (2, 5, 10), (3, 5, -1);"
            "CREATE TABLE ScriptComponent (id INT32, script_name TEXT4, client_script_name TEXT4);"
            "INSERT INTO ScriptComponent VALUES (10, 'scripts\\ai\\L_SERVER.lua', 'scripts\\client\\NPC.lua'), (12, NULL, 'scripts\\none.lua');"
            "CREATE TABLE ZoneTable (zoneID INT32, zoneName TEXT4, scriptID INT32); INSERT INTO ZoneTable VALUES (7, 'a\\z.luz', 12);"
            "CREATE TABLE Other (id INT32, whatever TEXT4); INSERT INTO Other VALUES (5, 'scripts\\o_mis.lua');");
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    QString error, status;
    QObject::connect(&editor, &Editor::failed, [&](const QString& m) { error = m; });

    // The index
    const auto index = ScriptIndex::read(res);
    using Kind = ScriptIndex::Fact::Kind;
    CHECK(index->scripts() == 4 && index->broken().size() == 1 && index->broken().contains("scripts/broken.lua"));
    CHECK(index->handler("onUse") && index->handler("onUse")->count == 2 && index->find(Kind::Method, "GAMEOBJ", "GetTimer") && index->find(Kind::Method, "GetTimer()", "AddTimerWithCancel"));
    const auto* bubble = index->find(Kind::Method, "self", "DisplayChatBubble");
    CHECK(bubble && bubble->arguments == QStringList("wsText") && bubble->file == "scripts/Client/npc.lua" && bubble->line == 3);
    CHECK(index->find(Kind::Field, "onProximityUpdate", "status") && index->needing("scripts/o_mis.lua").size() == 1);

    // Checks
    auto said = [&](const char* text) {
        QStringList out;
        for (const auto& p : check_script(text, res, index.get())) out << QString("%1%2 %3").arg(p.error ? "E" : "W").arg(p.line).arg(p.text);
        return out;
    };
    CHECK(said("local a = 1\nfunction onStartup(self) a = 2 end").isEmpty());
    auto typo = said("function onProximtyUpdate(self, msg) end");
    CHECK(typo.size() == 1 && typo[0].startsWith("W1") && typo[0].contains("mean onProximityUpdate?"));
    CHECK(said("function OnStartup(self) end").value(0).contains("mean onStartup?") && said("function onlyMine(self) end").isEmpty());
    CHECK(said("\nfunction onStartup(self) self:DisplayChatBuble{} end").value(0).contains("mean DisplayChatBubble?") && said("self:SomethingElse()").isEmpty());
    const auto missing = said("function onStartup(self)\n\ttarget = 1\n\tshared = 2\n\tself:SetVar(target)\nend\nfunction x() print(shared) end");
    CHECK(missing.size() == 1 && missing[0].startsWith("W2 target"));
    CHECK(said("require('o_mis') function x() SHARED = 2 end").isEmpty() && said("require('ai/none')").value(0).startsWith("W1 scripts/ai/none.lua is not"));
    CHECK(said("x = = 1").value(0).startsWith("E1"));

    // Completion
    auto offers = [&](const char* text) { return complete_script(text, QString(text).size(), *index).words; };
    CHECK(offers("function onC") == QStringList("onClientUse(self, msg)") && offers("self:Display") == QStringList("DisplayChatBubble") && offers("GAMEOBJ:") == QStringList("GetTimer"));
    CHECK(offers("GAMEOBJ:GetTimer():") == QStringList("AddTimerWithCancel") && offers("function onProximityUpdate(self, msg)\n x = msg.") == QStringList("status"));
    CHECK(offers("self:DisplayChatBubble{ ") == QStringList("wsText") && offers("-- self:").isEmpty() && offers("x = 'self:").isEmpty() && offers("local target = 1\nx = tar") == QStringList("target"));

    // Who names them
    auto uses = script_uses(db);
    CHECK(uses.size() == 6);  // two scripts for two objects, one for the zone, one elsewhere
    CHECK(only_for_server("scripts/ai/L_SERVER.lua", uses) && !only_for_server("scripts/client/npc.lua", uses) && only_for_server("scripts/x_server.lua", uses));
    CHECK(scripts_of(db, 1).shared && scripts_of(db, 3).registry && !scripts_of(db, 3).row && scripts_of_zone(db, 7).client == "scripts\\none.lua");
    CHECK(find_in_scripts(res, "CHATBUBBLE").size() == 1);

    // The panel
    ScriptsPanel panel(editor, names);
    QObject::connect(&panel, &ScriptsPanel::status_message, [&](const QString& m) { status = m; });
    panel.wait();
    CHECK(panel.index() && panel.index()->scripts() == 4 && panel.list(1)->topLevelItemCount() > 8);
    CHECK(!panel.open_script("scripts\\none.lua") && status.contains("not among") && panel.open_script("scripts\\client\\NPC.lua", 3));
    CHECK(panel.current() == "scripts/client/npc.lua" && panel.edit()->textCursor().blockNumber() == 2 && panel.problems().empty() && panel.unsaved().isEmpty());
    CHECK(panel.list(3)->topLevelItemCount() == 2);  // objects 1 and 2
    auto type = [&](const QString& text) { panel.edit()->textCursor().insertText(text); };
    type("\tprint(\"new\")\n");
    CHECK(panel.unsaved() == QStringList("scripts/Client/npc.lua") && get(scripts + "Client/npc.lua") == shipped);
    CHECK(panel.open_script("scripts/o_mis.lua") && panel.unsaved().size() == 1);  // kept while another one is open
    CHECK(panel.open_script("scripts/client/npc.lua") && panel.edit()->toPlainText().contains("new") && panel.save() && panel.unsaved().isEmpty());
    QByteArray changed = shipped;
    changed.insert(shipped.indexOf("\tself:"), "\tprint(\"new\")\r\n");
    CHECK(get(scripts + "Client/npc.lua") == changed && undo.count() == 1);  // the \n of the line below is still one
    CHECK(ScriptIndex::read(res)->find(Kind::Method, "self", "DisplayChatBubble")->line == 3);  // the client's own counts
    undo.undo();
    CHECK(get(scripts + "Client/npc.lua") == shipped && !panel.edit()->toPlainText().contains("new") && panel.unsaved().isEmpty());
    undo.redo();
    CHECK(panel.edit()->toPlainText().contains("new"));
    undo.undo();
    // Another program wrote it
    type("-- mine\n");
    put(scripts + "Client/npc.lua", "-- theirs");
    CHECK(!panel.save() && status.contains("another program") && get(scripts + "Client/npc.lua") == "-- theirs" && panel.unsaved().size() == 1);
    CHECK(panel.save(true) && get(scripts + "Client/npc.lua").contains("mine"));
    type(QString::fromUtf8("-- \xE4\xBD\xA0"));
    CHECK(!panel.save() && error.contains("not a letter") && panel.unsaved().size() == 1);
    panel.discard();
    CHECK(panel.unsaved().isEmpty() && panel.edit()->toPlainText().contains("mine"));
    type("end end");
    panel.check();
    CHECK(!panel.problems().empty() && panel.problems()[0].error && panel.list(0)->topLevelItemCount() == static_cast<int>(panel.problems().size()));
    panel.discard();

    // New ones: an object that shares, one with an empty component, one without
    const auto& templates = script_templates();
    for (const ScriptTemplate& t : templates) CHECK(!read_lua(t.text).error);
    CHECK(panel.new_script(1, "mine", templates[0]) && panel.current() == "scripts/mods/mine.lua" && get(scripts + "mods/mine.lua").startsWith("-- Says"));
    CHECK(scripts_of(db, 1).client == "scripts\\mods\\mine.lua" && scripts_of(db, 1).server == "scripts\\ai\\L_SERVER.lua" && !scripts_of(db, 1).shared && scripts_of(db, 1).component == 13);
    CHECK(scripts_of(db, 2).client == "scripts\\client\\NPC.lua" && scripts_of(db, 2).component == 10);
    CHECK(!panel.new_script(1, "MINE", templates[1]) && error.contains("already") && !panel.new_script(1, "../x", templates[1]) && !panel.new_script(99, "other", templates[1]) && !QFileInfo::exists(scripts + "mods/other.lua"));
    CHECK(panel.new_script(1, "second", templates[1]) && scripts_of(db, 1).component == 13);  // its own row by now
    CHECK(panel.new_script(3, "third", templates[2]) && scripts_of(db, 3).client.contains("third") && one(db, "SELECT COUNT(*) FROM ComponentsRegistry WHERE id=3") == "1");
    CHECK(panel.new_script(4, "fourth", templates.back()) && scripts_of(db, 4).server.contains("fourth") && scripts_of(db, 4).client.isEmpty());
    undo.undo();
    CHECK(!scripts_of(db, 4).registry && !QFileInfo::exists(scripts + "mods/fourth.lua") && panel.current().isEmpty());
    CHECK(ScriptIndex::read(res)->scripts() == 4);  // still only the client's
}

// With every script of the client
static void test_client_scripts(const char* path, const QString& res) {
    DbManager db;
    db.open(path, false);
    QElapsedTimer timer;
    timer.start();
    const auto index = ScriptIndex::read(res);
    const qint64 read = timer.restart();
    const auto uses = script_uses(db);
    const qint64 named = timer.restart();
    const auto in_zones = zone_script_uses(res, zone_folders(db));
    std::printf("scripts: %d read in %lld ms, %zu functions and messages; %zu uses in the database in %lld ms, %zu in zones in %lld ms\n", index->scripts(), read, index->facts().size(),
                uses.size(), named, in_zones.size(), timer.elapsed());
    if (index->scripts() != 1798) return;  // not the 1.10.64 client as it came
    // luac 5.1 refuses the same ones, at the same lines
    const QMap<QString, int> broken = {{"scripts/ai/act/l_npc_meteor1.lua", 10}, {"scripts/ai/act/l_npc_meteor2.lua", 10}, {"scripts/ai/act/l_npc_meteor3.lua", 10}, {"scripts/ai/act/l_npc_meteor4.lua", 10},
                                       {"scripts/ai/dmb/l_switch_shipwheel.lua", 21}, {"scripts/ai/pets/l_pet_bouncer_client.lua", 104}, {"scripts/ai/pets/l_pet_switch_client.lua", 57},
                                       {"scripts/ai/snd/l_music_collide.lua", 12}, {"scripts/ai/minigame/ag_battle/ag_battle_strike_maelstrom_effects_01.lua", 3},
                                       {"scripts/ai/minigame/objects/minigaeme_deathplane.lua", 12}, {"scripts/ai/minigame/siege/client/seiege_timer_client.lua", 18},
                                       {"scripts/ai/minigame/siege/objects/loot_capture_object_client.lua", 8}, {"scripts/ai/wild/l_gp_control-vine.lua", 38},
                                       {"scripts/client/ai/np/l_np_statue_scene_1.lua", 101}, {"scripts/ai/spidercave/spider_boss_battle/spider_model.lua", 14}};
    CHECK(index->broken().keys() == broken.keys());
    for (auto it = broken.begin(); it != broken.end(); ++it) CHECK(index->broken().value(it.key()).line == it.value());
    int warnings = 0, with = 0;
    for (const QString& file : script_files(res)) {
        QFile f(res + "/" + file);
        CHECK(f.open(QIODevice::ReadOnly));
        const QByteArray bytes = f.readAll();
        const ScriptText text(bytes);
        QByteArray round = text.with(text.text() + "x");  // goes by lines, not by the shortcut for the same text
        round.chop(1);
        CHECK(round == bytes);
        const int found = static_cast<int>(check_script(text.text(), res, index.get()).size());
        warnings += found;
        with += found > 0;
    }
    std::printf("scripts: %d warnings and errors in %d of the game's own\n", warnings, with);
    using Kind = ScriptIndex::Fact::Kind;
    CHECK(index->handler("onStartup")->scripts > 900 && index->find(Kind::Method, "self", "PlayFXEffect")->arguments.contains("effectID") && index->find(Kind::Field, "onProximityUpdate", "objId"));
    // What the templates use, the game's scripts use
    for (const ScriptTemplate& t : script_templates()) {
        const auto problems = check_script(t.text, res, index.get());
        CHECK(problems.empty());
        const auto code = read_lua(t.text);
        for (const auto& c : code.calls) CHECK(index->find(Kind::Method, script_owner(c.owner), c.name));
        for (const auto& f : code.fields) CHECK(index->find(Kind::Field, f.handler, f.name));
    }
    CHECK(uses.size() > 1500 && in_zones.size() > 20);
}

// With the client's files as well
static void test_minifig(const char* path, const QString& res) {
    DbManager db;
    db.open(path, false);
    CHECK(is_res_folder(res));
    MinifigLook look;
    look.chest = 1;  // Bright Blue
    look.legs = 0;   // Bright Red
    look.chestdecal = 1;
    auto near = [](QColor a, QColor b) { return std::abs(a.red() - b.red()) < 4 && std::abs(a.green() - b.green()) < 4 && std::abs(a.blue() - b.blue()) < 4; };
    QImage t = minifig_texture(db, res, look);
    CHECK(t.size() == QSize(512, 512));
    CHECK(near(t.pixelColor(450, 60), brick_color(db, 1)));  // a sleeve
    CHECK(near(t.pixelColor(20, 500), brick_color(db, 0)));  // a leg
    for (const QPoint skin : {QPoint(5, 5), QPoint(300, 60)}) CHECK(near(t.pixelColor(skin), brick_color(db, 2)));  // head, hand
    QImage other = minifig_texture(db, res, [&] { MinifigLook l = look; l.mouth = 5; return l; }());
    CHECK(other != t && other.copy(0, 128, 512, 384) == t.copy(0, 128, 512, 384));  // only the face
    CHECK(item_color(db, 16277) == brick_color(db, 0) && !item_color(db, 1727));  // Hood of Flames; the jetpack has none
    // A worn shirt goes over the look's own
    look.wears = {4330};  // Reddish Brown Shirt 10
    t = minifig_texture(db, res, look);
    CHECK(near(t.pixelColor(450, 60), brick_color(db, 9)) && near(t.pixelColor(20, 500), brick_color(db, 0)));
}

static void test_npc(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("npc.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    DbManager db, before;
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    db.open(copy);
    before.open(path, false);
    const std::string original = dir.filePath("original.sqlite").toStdString();
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    RecordPanel panel(editor, names);
    panel.reload();
    NpcPlan plan;
    CHECK(!copy_looks(db, 6086, plan));  // a hat
    const qlonglong other = one(db, "SELECT c.id FROM ComponentsRegistry c JOIN ComponentsRegistry i ON i.id=c.id AND i.component_type=17"
                                    " JOIN ComponentsRegistry m ON m.id=c.id AND m.component_type=73 WHERE c.component_type=35 LIMIT 1").toLongLong();
    CHECK(copy_looks(db, other, plan) && !plan.wears.empty());
    plan.name = "Test NPC";
    plan.skills = {1};
    plan.shop = NpcPlan::Shop{44};
    plan.missions = {{308, true, true}, {2048, true, false}};  // 2048 has no giver
    plan.server_script = "scripts\\test.lua";
    CHECK(panel.add_npc(plan));
    const std::string id = std::to_string(panel.current());
    CHECK(id == std::to_string(free_number(before, "Objects", "id")) && panel.current() < 1000000);  // not after the few far above all others
    CHECK(one(db, "SELECT group_concat(component_type) FROM (SELECT component_type FROM ComponentsRegistry WHERE id=" + id + " ORDER BY 1)") == "2,3,5,7,9,16,17,35,73");
    // Every component has its row
    for (const auto& [type, table] : {std::pair(2, "RenderComponent"), {3, "PhysicsComponent"}, {5, "ScriptComponent"}, {7, "DestructibleComponent"}, {16, "VendorComponent"},
                                      {17, "InventoryComponent"}, {35, "MinifigComponent"}, {73, "MissionNPCComponent"}})
        CHECK(one(db, std::string("SELECT count(*)>0 FROM ") + table + " WHERE id=(SELECT component_id FROM ComponentsRegistry WHERE id=" + id +
                          " AND component_type=" + std::to_string(type) + ")") == "1");
    CHECK(one(db, "SELECT offer_objectID FROM Missions WHERE id=2048").toString().toStdString() == id);
    CHECK(one(db, "SELECT offer_objectID FROM Missions WHERE id=308") == one(before, "SELECT offer_objectID FROM Missions WHERE id=308"));
    NpcPlan again;
    CHECK(copy_looks(db, panel.current(), again) && again.wears == plan.wears && again.chest == plan.chest && again.mouth == plan.mouth);
    undo.undo();
    CHECK(compare(db, original).empty());
    // A shop with goods of its own, filled in the form
    {
        NpcPlan seller;
        seller.name = "Seller";
        seller.shop = NpcPlan::Shop{};
        CHECK(panel.add_npc(seller));
        FormPanel* form = panel.form();
        const std::string mine = "SELECT LootMatrixIndex FROM VendorComponent WHERE id=(SELECT component_id FROM ComponentsRegistry WHERE component_type=16 AND id=" + std::to_string(panel.current()) + ")";
        const qlonglong matrix = one(db, mine).toLongLong();
        CHECK(matrix == free_number(before, "LootMatrixIndex", "LootMatrixIndex") && goods_of(db, matrix).empty() && users_of_matrix(db, matrix) == 1);
        CHECK(form->add_good(6086) && form->add_good(1727) && !form->add_good(1727));
        const auto goods = goods_of(db, matrix);
        CHECK(goods.size() == 2 && goods[0].own && goods[1].own && goods[0].item == 6086);
        CHECK(one(db, "SELECT count(*)=1 AND min(minToDrop)=1 AND min(maxToDrop)=0 FROM LootMatrix WHERE LootMatrixIndex=" + std::to_string(matrix)) == "1");
        CHECK(one(db, "SELECT count(*)=count(DISTINCT id) FROM LootTable") == "1" && one(db, "SELECT count(*)=count(DISTINCT id) FROM LootMatrix") == "1");
        // The list of another shop is not touched: it gets a copy first
        const qlonglong theirs = one(db, "SELECT LootMatrixIndex FROM VendorComponent WHERE LootMatrixIndex IN (SELECT LootMatrixIndex FROM LootMatrix) GROUP BY 1 HAVING count(*)>1 LIMIT 1").toLongLong();
        const size_t had = goods_of(db, theirs).size();
        CHECK(theirs > 0 && had > 0 && editor.run("x", [&](Batch& b) { b.set("VendorComponent", one(db, "SELECT max(rowid) FROM VendorComponent").toLongLong(), "LootMatrixIndex", theirs); }));
        CHECK(users_of_matrix(db, theirs) > 2 && form->own_goods());
        const qlonglong copy = one(db, mine).toLongLong();
        CHECK(copy != theirs && copy != matrix && goods_of(db, copy).size() == had && form->add_good(6086) && goods_of(db, copy).size() == had + 1 && goods_of(db, theirs).size() == had);
        while (undo.canUndo()) undo.undo();
        CHECK(compare(db, original).empty());
    }
    // One mistake, and nothing is written.
    plan.missions.push_back({99999999});
    CHECK(!panel.add_npc(plan) && compare(db, original).empty());
}

static void test_enemy(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("enemy.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    FormPanel form(editor, names);
    // Every enemy, and that only looking changes nothing
    int shown = 0;
    std::vector<qlonglong> enemies;
    db.query("SELECT id FROM Objects WHERE type='Enemies';", [&](sqlite3_stmt* s) { enemies.push_back(sqlite3_column_int64(s, 0)); });
    for (qlonglong id : enemies)
        if (form.can_show("Objects", id)) {
            form.show_record("Objects", id);
            ++shown;
        }
    std::printf("  %d of %zu enemies have a form\n", shown, enemies.size());
    CHECK(shown > 240 && undo.count() == 0 && compare(db, original).empty());

    // What it drops is the other side of where an item comes from.
    const qlonglong boss = 12591, blade = 7068;  // Kinga Hurl, Worthy Force Blade
    const qlonglong matrix = one(db, "SELECT d.LootMatrixIndex FROM ComponentsRegistry c JOIN DestructibleComponent d ON d.id=c.component_id WHERE c.component_type=7 AND c.id=12591").toLongLong();
    double here = -1, there = -2;
    for (const auto& [lot, chance] : contents_of(db, matrix)) if (lot == blade) here = chance;
    for (const ItemSource& s : item_sources(db, blade)) if (s.table == "Objects" && s.key == boss) there = s.chance;
    CHECK(here > 0 && std::abs(here - there) < 1e-9);
    CHECK(chance_text(0.09375) == "9.38 %" && chance_text(0.00001) == "under 0.01 %" && chance_text(1) == "100.0 %" && chance_text(0) == "0.00 %");

    // The faction is in two columns; a passive one learns to fight and walk.
    form.show_record("Objects", boss);
    QComboBox* faction = nullptr;
    for (auto* box : form.findChildren<QComboBox*>()) if (box->findText("6  Smashable") >= 0) faction = box;
    CHECK(faction && faction->currentData().toInt() == one(db, "SELECT d.faction FROM ComponentsRegistry c JOIN DestructibleComponent d ON d.id=c.component_id WHERE c.component_type=7 AND c.id=12591").toInt());
    if (faction) emit faction->activated(faction->findText("6  Smashable"));
    CHECK(one(db, "SELECT d.faction||'|'||d.factionList FROM ComponentsRegistry c JOIN DestructibleComponent d ON d.id=c.component_id WHERE c.component_type=7 AND c.id=12591") == "6|6");
    const qlonglong still = one(db, "SELECT c.id FROM ComponentsRegistry c JOIN DestructibleComponent d ON d.id=c.component_id WHERE c.component_type=7 AND NOT EXISTS"
                                    " (SELECT 1 FROM ComponentsRegistry k WHERE k.id=c.id AND k.component_type IN (11,31,60)) LIMIT 1").toLongLong();
    form.show_record("Objects", still);
    CHECK(form.add_combat() && form.add_wander());
    CHECK(one(db, "SELECT count(*) FROM ComponentsRegistry c JOIN BaseCombatAIComponent b ON b.id=c.component_id WHERE c.component_type=60 AND c.id=" + std::to_string(still)) == "1");
    CHECK(one(db, "SELECT count(*) FROM ComponentsRegistry c JOIN MovementAIComponent b ON b.id=c.component_id WHERE c.component_type=31 AND c.id=" + std::to_string(still)) == "1");
    while (undo.canUndo()) undo.undo();
    CHECK(compare(db, original).empty());
}

static void test_item_set(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("set.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    FormPanel form(editor, names);
    std::vector<qlonglong> sets;
    db.query("SELECT setID FROM ItemSets;", [&](sqlite3_stmt* s) { sets.push_back(sqlite3_column_int64(s, 0)); });
    for (qlonglong id : sets) form.show_record("ItemSets", id);
    CHECK(sets.size() > 40 && undo.count() == 0 && compare(db, original).empty());

    form.show_record("ItemSets", 2);  // Engineer, rank 1: 7356, 7370, 7382, 7394
    CHECK(form.outfit().size() == 4);
    auto ids = [&] { return one(db, "SELECT itemIDs FROM ItemSets WHERE setID=2").toString(); };
    CHECK(form.add_piece(6086) && !form.add_piece(6086) && ids() == "7356, 7370, 7382, 7394, 6086");
    CHECK(form.remove_piece(7370) && !form.remove_piece(7370) && ids() == "7356, 7382, 7394, 6086");
    // A first bonus makes a skill set; the next one goes into the same.
    CHECK(!one(db, "SELECT skillSetWith2 FROM ItemSets WHERE setID=2").isValid());
    CHECK(form.add_bonus(2, 361) && form.add_bonus(2, 362) && !form.add_bonus(7, 361));
    CHECK(one(db, "SELECT group_concat(k.SkillID) FROM ItemSets i JOIN ItemSetSkills k ON k.SkillSetID=i.skillSetWith2 WHERE i.setID=2") == "361,362");
    CHECK(one(db, "SELECT count(*) FROM ItemSets WHERE skillSetWith2=(SELECT skillSetWith2 FROM ItemSets WHERE setID=2)") == "1");
    // One's own copy of a bonus that two sets have
    const qlonglong shared = one(db, "SELECT skillSetWith4 FROM ItemSets WHERE skillSetWith4>0 GROUP BY 1 HAVING count(*)>1 LIMIT 1").toLongLong();
    const qlonglong user = one(db, "SELECT min(setID) FROM ItemSets WHERE skillSetWith4=" + std::to_string(shared)).toLongLong();
    auto skills = [&] { return one(db, "SELECT group_concat(k.SkillID) FROM ItemSets i JOIN ItemSetSkills k ON k.SkillSetID=i.skillSetWith4 WHERE i.setID=" + std::to_string(user)).toString(); };
    const QString before = skills();
    form.show_record("ItemSets", user);
    CHECK(shared > 0 && form.own_bonus(4) && skills() == before && !before.isEmpty());
    CHECK(one(db, "SELECT skillSetWith4 FROM ItemSets WHERE setID=" + std::to_string(user)).toLongLong() != shared);
    while (undo.canUndo()) undo.undo();
    CHECK(compare(db, original).empty());
}

static void test_activity(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("activity.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    FormPanel form(editor, names);
    std::vector<qlonglong> all;
    db.query("SELECT ActivityID FROM Activities;", [&](sqlite3_stmt* s) { all.push_back(sqlite3_column_int64(s, 0)); });
    for (qlonglong id : all) {
        CHECK(form.can_show("Activities", id));
        form.show_record("Activities", id);
    }
    CHECK(all.size() > 150 && undo.count() == 0 && compare(db, original).empty());
    auto labels = [&](const QString& text) {
        int n = 0;
        for (auto* l : form.findChildren<QLabel*>()) n += l->text() == text;
        return n;
    };
    form.show_record("Activities", 39);  // Keelhaul Canyon Racetrack, two to six players
    CHECK(names.name("Activities", 37).startsWith("PvP Siege") && names.all("Activities", "ActivityID")[37].startsWith("PvP Siege"));
    CHECK(labels("250 coins") == 2 && labels("1 of 2") == 1 && labels("6 of 6") == 1 && labels("Score") == 20);
    form.show_record("Activities", 1);  // Avant Gardens Monument Race: -1, 3000, 5000, 8000
    CHECK(labels("From score") == 4 && labels("3 to 5 coins") == 4);
    CHECK(form.add_reward());
    CHECK(one(db, "SELECT max(activityRating) FROM ActivityRewards WHERE objectTemplate=1") == "8001");
    CHECK(one(db, "SELECT count(*)-count(DISTINCT ActivityRewardIndex) FROM ActivityRewards") == one(db, "SELECT count(*)-count(DISTINCT ActivityRewardIndex) FROM (SELECT * FROM ActivityRewards WHERE NOT (objectTemplate=1 AND activityRating=8001))"));
    const qlonglong bare = one(db, "SELECT ActivityID FROM Activities WHERE ActivityID NOT IN (SELECT objectTemplate FROM ActivityRewards) LIMIT 1").toLongLong();
    form.show_record("Activities", bare);
    CHECK(bare > 0 && form.add_reward() && one(db, "SELECT activityRating FROM ActivityRewards WHERE objectTemplate=" + std::to_string(bare)) == "1");
    while (undo.canUndo()) undo.undo();
    CHECK(compare(db, original).empty());
}

static void test_outline() {
    const Outline square = read_outline("0 5 0 10 5 0  10 6 10 0 5 10 ");
    CHECK(square.whole && square.corners.size() == 4 && square.area() == 100 && square.heights[2] == 6);
    CHECK(!read_outline("1 2 3 4").whole && read_outline("1 2 3 4").corners.size() == 1);
    CHECK(!read_outline("1 x 3").whole && read_outline("").whole && read_outline("").corners.isEmpty());
}

// The flat maps lie as the game's own: x to the left, z up
static void test_map_directions() {
    auto middle_of = [](const QImage& image, auto wanted) {
        double x = 0, y = 0, n = 0;
        for (int py = 0; py < image.height(); ++py)
            for (int px = 0; px < image.width(); ++px)
                if (wanted(image.pixelColor(px, py))) { x += px; y += py; ++n; }
        return n > 0 ? QPointF(x / n, y / n) : QPointF(-1, -1);
    };
    auto red = [](const QColor& c) { return c.red() > 180 && c.green() < 90 && c.blue() < 90; };
    auto green = [](const QColor& c) { return c.green() > c.red() + 90 && c.green() > c.blue() + 90; };
    ZoneMap map;
    map.resize(400, 414);  // the room for the map is 372 x 372, its middle at 200, 200
    map.show_places({{0, 0}, {100, 0}, {0, 100}, {100, 100}});
    map.grab();
    auto drawn = [&](auto wanted) { return middle_of(map.grab().toImage().scaled(map.size()), wanted); };
    map.mark(QPointF(90, 50), 0);
    const QPointF at = drawn(red);
    CHECK(at.x() < 80 && at.y() < 200);  // left, and its arrow up
    map.mark(QPointF(50, 90), 90);
    const QPointF turned = drawn(red);
    CHECK(turned.y() < 80 && turned.x() < 200);  // up, and its arrow to the left

    // A click gives the spot that is drawn there
    std::vector<QPointF> asked;
    QObject::connect(&map, &ZoneMap::clicked, [&](QPointF spot) { asked.push_back(spot); });
    auto mouse = [&](QEvent::Type type, QPointF pixel) {
        const bool up = type == QEvent::MouseButtonRelease;
        QMouseEvent e(type, pixel, map.mapToGlobal(pixel), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, up ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&map, &e);
    };
    auto click = [&](QPointF pixel) {
        mouse(QEvent::MouseButtonPress, pixel);
        mouse(QEvent::MouseButtonRelease, pixel);
        return asked.empty() ? QPointF() : asked.back();
    };
    const QPointF corner = click({20, 20}), other = click({380, 380});
    CHECK(asked.size() == 2 && corner.x() > 95 && corner.y() > 95 && other.x() < 5 && other.y() < 5);
    // Dragging takes the map along
    mouse(QEvent::MouseButtonPress, {200, 200});
    mouse(QEvent::MouseMove, {260, 230});
    mouse(QEvent::MouseButtonRelease, {260, 230});
    const QPointF moved = drawn(red) - turned;
    CHECK(asked.size() == 2 && std::abs(moved.x() - 60) < 2 && std::abs(moved.y() - 30) < 2);
    const QPointF same = click({80, 50});
    CHECK(std::abs(same.x() - corner.x()) < 0.01 && std::abs(same.y() - corner.y()) < 0.01);

    // The ground's picture has x along its rows and z down its columns: high x, low z is left and below
    QImage ground(100, 100, QImage::Format_ARGB32);
    ground.fill(Qt::black);
    for (int z = 0; z < 20; ++z) for (int x = 80; x < 100; ++x) ground.setPixelColor(x, z, QColor(0, 255, 0));
    map.show_places({{0, 0}, {100, 100}});
    map.show_ground(ground, QRectF(0, 0, 100, 100));
    const QPointF field = drawn(green);
    CHECK(field.x() > 20 && field.x() < 100 && field.y() > 300);

    // An outline that is widest at high x and high z
    OutlineView outline;
    outline.resize(230, 230);
    outline.show_path("0 0 100  100 0 100  100 0 0");
    const QColor base = outline.palette().color(QPalette::Base);
    QImage shape = outline.grab().toImage().scaled(outline.size());
    CHECK(shape.pixelColor(60, 60) != base && shape.pixelColor(170, 160) == base);
}

static void test_property(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("property.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    FormPanel form(editor, names);
    std::vector<qlonglong> all;
    db.query("SELECT id FROM PropertyTemplate;", [&](sqlite3_stmt* s) { all.push_back(sqlite3_column_int64(s, 0)); });
    int broken = 0;
    for (qlonglong id : all) {
        CHECK(form.can_show("PropertyTemplate", id));
        form.show_record("PropertyTemplate", id);
        broken += !form.findChild<OutlineView*>()->outline().whole;
    }
    std::printf("  %zu properties, %d with a broken outline\n", all.size(), broken);
    CHECK(all.size() > 70 && undo.count() == 0 && compare(db, original).empty());
    form.show_record("PropertyTemplate", 25189);  // Nimbus Isle, a rectangle
    const Outline& isle = form.findChild<OutlineView*>()->outline();
    CHECK(isle.corners.size() == 4 && std::abs(isle.area() - 138.4 * 126.6) < 1);
    auto* ways = form.findChild<QTreeWidget*>();
    CHECK(ways && ways->topLevelItemCount() == 2);

    RecordPanel panel(editor, names);
    panel.reload();
    panel.show_record("PropertyTemplate", 25189);
    CHECK(panel.current() == 25189 && panel.duplicate(panel.free_key(), false));
    undo.undo();
    CHECK(compare(db, original).empty());
}

// A small packed client, and a copy of it with everything in folders
static void test_unpack() {
    QTemporaryDir dir;
    auto put = [&](const QString& name, const QByteArray& bytes) {
        const QString path = dir.filePath(name);
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        CHECK(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
    };
    auto get = [&](const QString& name) { QFile f(dir.filePath(name)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)"); };
    auto md5 = [](const QByteArray& b) { return QCryptographicHash::hash(b, QCryptographicHash::Md5).toHex(); };
    QByteArray list = "[files]\n";
    lu::assets::PkFile pack;
    lu::assets::PkiFile index;
    index.version = 3;
    index.pack_paths = {"client\\res\\pack\\_loc\\one.pk"};
    auto packed = [&](const QByteArray& path, const QByteArray& bytes, bool listed = true) {
        if (listed) list += "client/res/" + path + "," + QByteArray::number(bytes.size()) + "," + md5(bytes) + ",1," + md5("") + "," + md5("") + "\n";
        const uint32_t key = lu::assets::pack_catalog_key(path.toStdString());
        lu::assets::PackIndexEntry e{};
        e.crc = key;
        e.uncompressed_size = e.compressed_size = static_cast<uint32_t>(bytes.size());
        std::memcpy(e.uncompressed_hash, md5(bytes).constData(), 32);
        std::memcpy(e.compressed_hash, md5(bytes).constData(), 32);
        pack.records.push_back(e);
        pack.stored.emplace_back(bytes.begin(), bytes.end());
        index.entries.push_back({key, -1, -1, 0, 0});
    };
    packed("mesh/a.nif", "model");
    packed("Textures/B.dds", "picture");
    packed("mesh/hidden.nif", "no name", false);
    list += "client/res/audio/c.fsb,5," + md5("sound") + ",1," + md5("") + "," + md5("") + "\n";
    list += "client/res/mesh/_loc/de_DE/a.nif,5," + md5("x") + ",1," + md5("") + "," + md5("") + "\n";
    list += "client/res/mesh/lost.nif,5," + md5("x") + ",1," + md5("") + "," + md5("") + "\n";
    pack.records.back().compressed_size = static_cast<uint32_t>(pack.stored.back().size());
    const auto bytes = lu::assets::pk_write(lu::assets::pk_compact(pack));
    put("lu/client/res/pack/_loc/One.pk", QByteArray(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())));
    const auto pki = lu::assets::pki_write(index);
    put("lu/client/res/audio/c.fsb", "sound");
    put("lu/client/res/textures/b.dds", "an old one beside the packs");
    put("lu/client/boot.cfg", "SERVERNAME=0:Mine,\r\nMANIFESTFILE=0:trunk.txt,\r\nUSE_CATALOG=7:1\r\n");
    auto refused = [](const auto& step) { try { step(); } catch (const DbError&) { return true; } return false; };
    CHECK(refused([&] { find_packed_client(dir.filePath("lu")); }));
    put("lu/versions/primary.pki", QByteArray(reinterpret_cast<const char*>(pki.data()), static_cast<qsizetype>(pki.size())));
    CHECK(refused([&] { find_packed_client(dir.filePath("lu")); }));
    put("lu/versions/trunk.txt", list);
    const PackedClient client = find_packed_client(dir.filePath("lu/client/res"));
    CHECK(client.files == 5 && find_packed_client(dir.filePath("lu")).client == client.client);
    CHECK(refused([&] { unpack_client(client, dir.filePath("lu/copy")); }) && refused([&] { unpack_client(client, dir.filePath("lu")); }));
    CHECK(refused([&] { unpack_client(client, dir.filePath("stopped"), [](int, int, const QString&) { return false; }); }) && !QFileInfo::exists(dir.filePath("stopped")));
    const Unpacking made = unpack_client(client, dir.filePath("copy"));
    CHECK(made.unpacked == 2 && made.copied == 5 && made.unnamed == 1 && made.other_languages == 1 && made.damaged.isEmpty() && made.missing == QStringList{"client/res/mesh/lost.nif"});
    CHECK(get("copy/client/res/mesh/a.nif") == "model" && get("copy/client/res/textures/b.dds") == "picture" && get("copy/client/res/audio/c.fsb") == "sound");
    CHECK(!QFileInfo::exists(dir.filePath("copy/client/res/pack")) && get("copy/client/boot.cfg") == "SERVERNAME=0:Mine,\r\nMANIFESTFILE=0:,\r\nUSE_CATALOG=7:0\r\n");
    CHECK(get("lu/client/boot.cfg").contains("USE_CATALOG=7:1") && get("lu/client/res/textures/b.dds").startsWith("an old"));
    CHECK(with_boot_setting("A=1:2\n", "B", "7:0") == "B=7:0,\nA=1:2\n" && with_boot_setting("", "B", "7:0") == "B=7:0");
}

// Everything that is wrong with a change, and nothing the game's own data had before
static void test_publish_check(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("check.sqlite").toStdString(), before = DbManager::backup_path(copy);
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(before);
    Names names(db);
    auto count = [](const std::vector<Finding>& all, Finding::Level level) { return std::count_if(all.begin(), all.end(), [&](const Finding& f) { return f.level == level; }); };
    auto has = [](const std::vector<Finding>& all, const QString& what, const QString& text) { return std::any_of(all.begin(), all.end(), [&](const Finding& f) { return f.what == what && f.text.contains(text); }); };
    QElapsedTimer clock;
    clock.start();
    auto found = check_before_publishing(db, names, before);
    CHECK(found.size() == 1 && found[0].level == Finding::Level::Note);
    QUndoStack undo;
    Editor editor(db, &undo);
    CHECK(editor.run("harmless", [&](Batch& b) { b.set("Objects", b.db.first("SELECT rowid FROM Objects WHERE id=1727;").toLongLong(), "name", "Another name"); }));
    found = check_before_publishing(db, names, before);
    CHECK(count(found, Finding::Level::Wrong) == 0 && count(found, Finding::Level::Look) == 0 && count(found, Finding::Level::Note) == 2);
    CHECK(editor.run("faults", [&](Batch& b) {
        b.insert("ComponentsRegistry", {{"id", 1727}, {"component_type", 2}, {"component_id", 99999999}});
        b.insert("Objects", {{"id", 1727}, {"name", "Twice"}});
        b.insert("Objects", {{"id", 99000001}, {"name", "Nobody"}, {"type", "NPC"}});
        b.insert("ComponentsRegistry", {{"id", 99000001}, {"component_type", 16}, {"component_id", 98999999}});
        b.insert("BehaviorParameter", {{"behaviorID", 3}, {"parameterID", "on_success"}, {"value", 98999998.0}});
    }));
    found = check_before_publishing(db, names, before);
    CHECK(has(found, "Names something that is not there", "99999999") && has(found, "Names something that is not there", "Behavior 3, on_success") && has(found, "Two things with one number", "1727"));
    CHECK(has(found, "A shop without goods", "99000001") && count(found, Finding::Level::Wrong) >= 4);
    std::printf("  checked before publishing three times in %lld ms\n", clock.elapsed());
    ReviewPanel panel(editor, names);
    panel.set_backup(before);
    CHECK(panel.check_all() == count(found, Finding::Level::Wrong) && panel.tree()->topLevelItemCount() >= 4);
    undo.undo();
    undo.undo();
    CHECK(panel.check_all() == 0);
}

// Objects in zones, in a client of our own with one small zone from the real one
static void test_places(const char* path, const char* real) {
    QTemporaryDir dir;
    auto get = [](const QString& p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)"); };
    const QString from = client_file(real, "maps/01_live_maps/lup_station/nd_starbase3001.luz");
    CHECK(!from.isEmpty());
    if (from.isEmpty()) return;
    const QString zone_folder = dir.filePath("res/maps/01_live_maps/lup_station");
    for (const char* f : {"res/mesh", "res/textures"}) QDir().mkpath(dir.filePath(f));
    QDir().mkpath(zone_folder);
    for (const QFileInfo& f : QFileInfo(from).dir().entryInfoList({"*.luz", "*.lvl", "*.raw"}, QDir::Files)) CHECK(QFile::copy(f.filePath(), zone_folder + "/" + f.fileName()));
    const std::string copy = dir.filePath("res/places.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    CHECK(QFileInfo(res_folder(copy)) == QFileInfo(dir.filePath("res")));  // or the real client would be changed
    if (QFileInfo(res_folder(copy)) != QFileInfo(dir.filePath("res"))) return;
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    QStringList said;
    QObject::connect(&editor, &Editor::failed, [&](const QString& m) { said << m; });
    const auto zones = zones_with_files(db, dir.filePath("res"));
    CHECK(!zones.empty());
    if (zones.empty()) return;
    const auto [zone, luz] = zones.front();
    const auto scenes = read_scenes(luz);
    CHECK(scenes.size() == 1 && scenes[0].places.size() == 95);
    const QString lvl = scenes[0].path;
    const QByteArray original = get(lvl);
    const auto ground = Ground::of(luz);
    CHECK(ground && !ground->picture().isNull() && ground->height(0, 0) && ground->scene(0, 0) == 0 && !ground->height(1e5, 0));

    constexpr qlonglong npc = 6000;  // any object
    ObjectZonesView view(editor, names);
    view.show_object(npc);
    const int before = view.tree()->topLevelItemCount();
    quint64 id = 0;
    {
        PlaceDialog dialog(editor, names, npc);
        CHECK(!dialog.choose_zone(-5) && dialog.choose_zone(zone) && !dialog.save());  // no spot yet
        dialog.choose_spot({10, 20});
        CHECK(std::abs(dialog.place().y - *ground->height(10, 20)) < 0.001);
        ScenePlace p = dialog.place();
        p.turn = 90;
        p.y += 2;
        p.spawner = true;
        p.respawn = 7.5;
        dialog.set_place(p);
        CHECK(dialog.save() && !dialog.done().isEmpty() && said.isEmpty());
        const auto now = read_scenes(luz)[0].places;
        CHECK(now.size() == 96 && now.back().lot == npc && now.back().spawner && std::abs(now.back().respawn - 7.5) < 1e-6 && std::abs(now.back().turn - 90) < 0.01 && std::abs(now.back().x - 10) < 0.001);
        id = now.back().id;
    }
    view.show_object(npc);
    CHECK(view.tree()->topLevelItemCount() == before + 1);
    // Moved: everything but the spot stays
    {
        PlaceDialog dialog(editor, names, npc);
        CHECK(dialog.choose_zone(zone) && !dialog.move(1) && dialog.move(id));
        dialog.choose_spot({30, 40});
        CHECK(dialog.save());
        const auto now = read_scenes(luz)[0].places;
        CHECK(now.size() == 96 && now.back().id == id && std::abs(now.back().z - 40) < 0.001 && std::abs(now.back().turn - 90) < 0.01 && now.back().spawner);
    }
    // One of the game's own, not touched: the file stays as it is
    {
        const QByteArray was = get(lvl);
        ScenePlace p = scenes[0].places[3];
        CHECK(put_place(original, p, {}) == original);
        PlaceDialog dialog(editor, names, p.lot);
        CHECK(dialog.choose_zone(zone) && dialog.move(p.id) && dialog.save() && get(lvl) == was);
    }
    ClientMods client(dir.path());
    CHECK(client.own_files().size() == 1 && client.altered().isEmpty() && client.mods().size() == 1);
    const int steps = undo.count();
    CHECK(steps == 2);

    // As a package: the files of this program go with it
    const QString place = client.place_of(lvl);
    ModPackage mine;
    mine.name = "Places";
    write_package_file(dir.filePath("places.cdpackage"), mine, {{place, client.own_file(place)}});
    undo.undo();
    undo.undo();
    CHECK(get(lvl) == original && ClientMods(dir.path()).mods().empty() && !QFileInfo::exists(dir.filePath("client_mods/original")));

    // Two mods with an object each in the same scene, and one of our own
    ScenePlace other;
    other.lot = 6001;
    other.x = -5;
    QByteArray theirs = put_place(original, other, {});
    theirs = drop_place(theirs, scenes[0].places[0].id);
    {
        QFile f(dir.filePath("theirs.lvl"));
        CHECK(f.open(QIODevice::WriteOnly) && f.write(theirs) == theirs.size());
    }
    ModPackage second;
    second.name = "Theirs";
    write_package_file(dir.filePath("theirs.cdpackage"), second, {{place, dir.filePath("theirs.lvl")}});
    ScenePlace own;
    own.lot = 6002;
    CHECK(editor.run("own", [&](Batch& b) { b.put_file(place, put_place(get(lvl), own, {})); }));
    ModsPanel mods(editor);
    QObject::connect(&mods, &ModsPanel::failed, [&](const QString& m) { said << m; });
    auto lots = [&] {
        std::set<qlonglong> out;
        for (const auto& p : read_scenes(luz)[0].places) if (p.lot == npc || p.lot == 6001 || p.lot == 6002) out.insert(p.lot);
        return out;
    };
    CHECK(mods.install(dir.filePath("places.cdpackage"), false) && lots() == (std::set<qlonglong>{npc, 6002}));
    CHECK(mods.install(dir.filePath("theirs.cdpackage"), false) && lots() == (std::set<qlonglong>{npc, 6001, 6002}) && read_scenes(luz)[0].places.size() == 97);
    CHECK(ClientMods(dir.path()).altered().isEmpty() && ClientMods(dir.path()).mods().back().id == ClientMods::kOwn);
    // What is changed now is kept without what the mods brought
    own = read_scenes(luz)[0].places.back();
    CHECK(own.lot == 6002);
    own.x = 77;
    CHECK(editor.run("own", [&](Batch& b) { b.put_file(place, put_place(get(lvl), own, {})); }));
    {
        const QByteArray kept = *ClientMods(dir.path()).own(place);
        CHECK(drop_place(kept, own.id) == original && lots().size() == 3);
    }
    CHECK(mods.remove("Places", false) && lots() == (std::set<qlonglong>{6001, 6002}));
    undo.undo();
    undo.undo();
    CHECK(lots() == (std::set<qlonglong>{6001}) && get(lvl) == theirs);
    CHECK(mods.remove("Theirs", false) && get(lvl) == original && said.isEmpty());

    // A step that fails takes its file back
    CHECK(!editor.run("bad", [&](Batch& b) {
        b.put_file(place, theirs);
        b.put_file("res/scripts/new.lua", "x");
        throw DbError("no");
    }));
    CHECK(get(lvl) == original && !QFileInfo::exists(dir.filePath("res/scripts")) && ClientMods(dir.path()).mods().empty());
    CHECK(!editor.run("bad", [&](Batch& b) { b.put_file("res/../x.lua", "x"); }) && said.size() == 2);

    // A zone of our own out of this one
    CHECK(folder_name("Pirate Cove! \xC3\xA9t\xC3\xA9 - 2") == "pirate_cove_ete_2" && free_zone_number(db) >= 59000);
    {
        const int rows = db.first("SELECT COUNT(*) FROM ZoneTable;").toInt(), tips = db.first("SELECT COUNT(*) FROM ZoneLoadingTips;").toInt();
        const int index_before = undo.index();
        OwnZone mine{zone, 60000, "My Station", "my_station", false};
        const qsizetype failed = said.size();
        CHECK(!editor.run("zone", [&](Batch& b) { OwnZone bad = mine; bad.number = 70000; make_zone(b, dir.filePath("res"), bad); }) && said.size() == failed + 1);
        CHECK(editor.run("zone", [&](Batch& b) { make_zone(b, dir.filePath("res"), mine); }));
        const auto made = read_zone(dir.filePath("res"), db.first("SELECT zoneName FROM ZoneTable WHERE zoneID=60000;").toString());
        CHECK(made && made->problems.isEmpty() && made->placements.size() == read_zone(dir.filePath("res"), db.first("SELECT zoneName FROM ZoneTable WHERE zoneID=?;", {zone}).toString())->placements.size());
        CHECK(made && made->path.contains("maps/mods/my_station/") && names.name("ZoneTable", 60000) == "My Station" && Ground::of(made->path));
        CHECK(!editor.run("again", [&](Batch& b) { make_zone(b, dir.filePath("res"), mine); }));
        mine.number = 60001;
        mine.folder = "empty";
        mine.without_life = true;
        CHECK(editor.run("zone", [&](Batch& b) { make_zone(b, dir.filePath("res"), mine); }));
        const auto empty = read_zone(dir.filePath("res"), db.first("SELECT zoneName FROM ZoneTable WHERE zoneID=60001;").toString());
        CHECK(empty && !empty->placements.empty() && empty->placements.size() < made->placements.size() && std::all_of(empty->placements.begin(), empty->placements.end(), [](const Placement& p) { return p.way == Placement::Way::Placed; }));
        undo.undo();
        undo.undo();
        CHECK(undo.index() == index_before && !QFileInfo::exists(dir.filePath("res/maps/mods")) && db.first("SELECT COUNT(*) FROM ZoneTable;").toInt() == rows && db.first("SELECT COUNT(*) FROM ZoneLoadingTips;").toInt() == tips);
    }

    // Taking out with the button
    view.show_object(scenes[0].places[0].lot);
    for (int i = 0; i < view.tree()->topLevelItemCount(); ++i)
        if (auto* top = view.tree()->topLevelItem(i); top->childCount()) view.tree()->setCurrentItem(top->child(0));
    CHECK(view.take_out(false) && read_scenes(luz)[0].places.size() == 94);
    undo.undo();
    CHECK(get(lvl) == original);
}

static void test_zone(const char* path, const char* res) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("zone.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    FormPanel form(editor, names);
    for (qlonglong id : {1000, 1100, 1150, 1200, 1302, 1601, 2000}) {
        CHECK(form.can_show("ZoneTable", id));
        form.show_record("ZoneTable", id);
    }
    CHECK(!form.can_show("ZoneTable", 999999) && undo.count() == 0 && compare(db, original).empty());
    form.show_record("ZoneTable", 1000);
    CHECK(form.add_summary() && form.add_loading_tip());
    CHECK(db.first("SELECT COUNT(*) FROM ZoneLoadingTips WHERE zoneid=1000;").toInt() >= 1);
    CHECK(db.first("SELECT COUNT(*) - COUNT(DISTINCT id) FROM ZoneLoadingTips;").toInt() == 0);
    undo.undo();
    undo.undo();
    CHECK(compare(db, original).empty());
    if (!res) return;

    QString why;
    CHECK(!read_zone(res, "", &why) && !why.isEmpty());
    why.clear();
    CHECK(!read_zone(res, "01_Live_Maps/no_such.luz", &why) && !why.isEmpty());
    const auto gardens = read_zone(res, "01_Live_Maps/Avant_Gardens/nd_avant_gardens.luz", &why);
    CHECK(gardens && gardens->problems.isEmpty() && gardens->scenes > 20);
    if (!gardens) return;
    int spawners = 0;
    std::set<QString> networks;
    for (const Placement& p : gardens->placements) {
        spawners += p.way == Placement::Way::Spawner;
        if (p.way == Placement::Way::Network) networks.insert(p.network);
    }
    CHECK(spawners == 302 && networks.size() == 51);
    size_t places = 0;
    std::set<QString> kinds, closed;
    QString last;
    for (const ZoneObject& o : objects_in(db, names, *gardens)) {
        places += static_cast<size_t>(o.placed + o.spawners + o.network_places);
        kinds.insert(o.kind);
        if (o.kind != last) CHECK(closed.insert(o.kind).second);  // every kind in one piece
        last = o.kind;
    }
    CHECK(places == gardens->placements.size() && kinds.contains("Mission givers") && kinds.contains("Shops") && kinds.contains("Enemies") && kinds.contains("Ways to other zones"));

    {   // A stray object does not shrink the map, a zone without any is shown whole
        std::vector<QPointF> grid;
        for (int x = 0; x < 20; ++x)
            for (int y = 0; y < 10; ++y) grid.emplace_back(x * 10, y * 10);
        CHECK(ZoneMap::frame(grid) == QRectF(0, 0, 190, 90) && ZoneMap::frame({}).isNull() && ZoneMap::frame({{5, 7}}) == QRectF(5, 7, 0, 0));
        grid.emplace_back(-30000, 90000);
        CHECK(ZoneMap::frame(grid) == QRectF(0, 0, 190, 90));
    }

    // The other way round: the Stromlings of Avant Gardens
    ZoneAtlas atlas;
    QElapsedTimer clock;
    clock.start();
    const size_t zones = atlas.zones(db, res).size();
    const qint64 first_time = clock.restart();
    const auto found = atlas.places_of(db, res, 4712);
    std::printf("  %zu zones in %lld ms, then %lld ms; Stromlings in %zu\n", zones, first_time, clock.elapsed(), found.size());
    const auto in_gardens = std::find_if(found.begin(), found.end(), [](const auto& p) { return p.entry.zone == 1100; });
    CHECK(zones > 25 && in_gardens != found.end());
    int stromlings = 0;
    for (const Placement& p : gardens->placements) stromlings += p.lot == 4712;
    CHECK(in_gardens != found.end() && in_gardens->placed + in_gardens->spawners + in_gardens->network_places == stromlings && stromlings > 50);
    CHECK(atlas.places_of(db, res, 999999).empty());
    // Both ways agree for everything in the zone
    for (const ZoneObject& o : objects_in(db, names, *gardens)) {
        const auto of = atlas.places_of(db, res, o.lot);
        const auto at = std::find_if(of.begin(), of.end(), [](const auto& p) { return p.entry.zone == 1100; });
        CHECK(at != of.end() && at->placed == o.placed && at->spawners == o.spawners && at->network_places == o.network_places);
    }

    int read = 0, broken = 0;
    std::vector<QString> files;
    db.query("SELECT DISTINCT zoneName FROM ZoneTable WHERE zoneName<>'';", [&](sqlite3_stmt* s) { files.push_back(db.text(s, 0)); });
    for (const QString& file : files)
        if (const auto zone = read_zone(res, file, &why)) {
            ++read;
            broken += static_cast<int>(zone->problems.size());
            for (const QString& p : zone->problems) std::printf("  %s: %s\n", qPrintable(file), qPrintable(p));
        } else if (!why.contains("is not among")) {
            std::printf("  %s\n", qPrintable(why));
            CHECK(false);
        }
    std::printf("  %d zones read, %d scenes not\n", read, broken);
    CHECK(read > 25);
}

static void test_animations(const char* path, const char* res) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("a.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    if (res) {
        QCoreApplication::setOrganizationName("tests");
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
        remember_res_folder(res);
    }
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    // Someone with group 34, a guard with a spear
    const qlonglong guard = db.first("SELECT c.id FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id WHERE c.component_type=2 AND r.animationGroupIDs='34'"
                                     " AND r.render_asset LIKE '%mf_%' ORDER BY c.id LIMIT 1;").toLongLong();
    CHECK(guard > 0 && animation_groups(db, guard) == std::vector<qlonglong>{34} && animation_groups(db, -5).empty());
    AnimationsView view(editor, names);
    view.show_object(guard);
    CHECK(view.tree()->topLevelItemCount() == 1);
    auto* group = view.tree()->topLevelItem(0);
    const int rows = db.first("SELECT COUNT(*) FROM Animations WHERE animationGroupID=34;").toInt();
    CHECK(group->childCount() == rows && rows > 5 && undo.count() == 0);
    if (res) {
        int played = 0;
        for (int i = 0; i < rows; ++i) {
            played += view.preview()->play_named(group->child(i)->text(1));
            // The camera is on the model, wherever the animation has it
            auto* gl = view.preview()->findChild<nif_viewer::NifGLWidget*>();
            float low[3], high[3];
            gl->computeVisibleBounds(low, high);
            const auto& at = gl->camera();
            for (const auto& [k, center] : {std::pair(0, at.centerX), {1, at.centerY}, {2, at.centerZ}}) CHECK(center > low[k] - 2 && center < high[k] + 2);
        }
        std::printf("  object %lld: %d of %d animations play, %d in the model's list\n", guard, played, rows, view.preview()->animations());
        CHECK(played == rows && !view.preview()->play_named("no_such") && view.preview()->message().contains("no animation"));
    }
    // Two rows for "idle" of the same weight
    int idle = 0;
    for (int i = 0; i < rows; ++i) idle += group->child(i)->text(0) == "idle" && group->child(i)->text(8) == "50 %";
    CHECK(idle == 2);
    // Group 2024 and then 2025: what both have comes from the first
    const qlonglong two = db.first("SELECT c.id FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id WHERE c.component_type=2 AND r.animationGroupIDs='2024,2025' LIMIT 1;").toLongLong();
    AnimationsView both(editor, names);
    both.show_object(two);
    CHECK(both.tree()->topLevelItemCount() == 2);
    std::set<QString> first;
    for (int i = 0; i < both.tree()->topLevelItem(0)->childCount(); ++i)
        if (auto* item = both.tree()->topLevelItem(0)->child(i); item->text(3).toDouble() > 0) first.insert(item->text(0).toLower());
    for (int i = 0; i < both.tree()->topLevelItem(0)->childCount(); ++i)
        if (auto* item = both.tree()->topLevelItem(0)->child(i); item->text(3).toDouble() == 0) first.erase(item->text(0).toLower());
    int unused = 0;
    for (int i = 0; i < both.tree()->topLevelItem(1)->childCount(); ++i) {
        auto* item = both.tree()->topLevelItem(1)->child(i);
        CHECK((item->text(8) == "not used") == first.contains(item->text(0).toLower()));
        unused += item->text(8) == "not used";
    }
    std::printf("  object %lld: %d rows of the second group are not used\n", two, unused);
    group->child(0)->setText(2, "0.25");
    CHECK(undo.count() == 1 && std::abs(db.first("SELECT chance_to_play FROM Animations WHERE rowid=?;", {group->child(0)->data(0, Qt::UserRole)}).toDouble() - 0.25) < 1e-6);
    CHECK(view.add_like(group->child(1)) && !view.add_like(group));
    view.show_object(guard);
    CHECK(view.tree()->topLevelItem(0)->childCount() == rows + 1);
    undo.undo();
    undo.undo();
    CHECK(compare(db, original).empty());
}

static void test_levels(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("levels.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    QStringList errors;
    QObject::connect(&editor, &Editor::failed, [&](const QString& m) { errors << m; });
    Names names(db);
    LevelsPanel panel(editor, names);
    panel.reload();
    const auto before = read_levels(db);
    CHECK(before.size() > 40 && before[1].number == 2 && before[1].step == before[1].score - before[0].score);
    CHECK(panel.table()->rowCount() == static_cast<int>(before.size()) && undo.count() == 0);

    // Twice as long from level 11 on: ten and below keep theirs
    CHECK(panel.scale(11, 2));
    auto after = read_levels(db);
    for (size_t i = 0; i < before.size(); ++i) CHECK(after[i].step == before[i].step * (before[i].number < 11 ? 1 : 2));
    undo.undo();
    panel.reload();
    CHECK(panel.scale(2, 1000) && errors.isEmpty());
    panel.reload();
    after = read_levels(db);
    CHECK(!panel.scale(2, 1000) && errors.size() == 1 && read_levels(db)[20].score == after[20].score);  // too much: nothing is written
    undo.undo();
    CHECK(compare(db, original).empty());

    // A step takes the later levels with it; a whole score does not.
    panel.reload();
    panel.table()->item(4, 2)->setText(QString::number(before[4].step + 10));
    after = read_levels(db);
    CHECK(after[3].score == before[3].score && after[4].score == before[4].score + 10 && after.back().score == before.back().score + 10);
    undo.undo();
    panel.reload();
    panel.table()->item(4, 1)->setText(QString::number(before[4].score + 10));
    after = read_levels(db);
    CHECK(after[4].score == before[4].score + 10 && after[5].score == before[5].score);
    CHECK(panel.add_level() && read_levels(db).size() == before.size() + 1);
    while (undo.canUndo()) undo.undo();
    CHECK(compare(db, original).empty());

    CHECK(reward_text(db, names, 4, 10, 1) == "10 more places in the backpack" && reward_text(db, names, 9, 525, 1) == "runs at 105 % speed");
    LevelChart& chart = *panel.chart();
    chart.resize(800, 300);
    chart.show_levels(before, {});
    CHECK(chart.level_at({76, 100}) == 1 && chart.level_at({784, 100}) == before.back().number && chart.level_at({10, 100}) == 0);

    // Racing: a part says what its points do, a car how it drives.
    FormPanel form(editor, names);
    const qlonglong part = one(db, "SELECT c.id FROM ComponentsRegistry c JOIN RacingModuleComponent r ON r.id=c.component_id WHERE c.component_type=63 AND r.acceleration>0 LIMIT 1").toLongLong();
    form.show_record("Objects", part);
    bool says = false;
    for (auto* l : form.findChildren<QLabel*>()) says |= l->text() == "each point: fEngineTorque +600";
    CHECK(part > 0 && says);
    CHECK(form.can_show("Objects", 8092));  // Custom Racing Car
    form.show_record("Objects", 8092);
    says = false;
    for (auto* l : form.findChildren<QLabel*>()) says |= l->text() == "Top speed";
    CHECK(says);
    while (undo.canUndo()) undo.undo();
    CHECK(compare(db, original).empty());
}

static void test_loot_run(const char* path) {
    CHECK(tries_for(0.5) == 4 && tries_for(1) == 1 && tries_for(0) == 0 && tries_for(0.1, 0.1) == 1);
    DbManager db;
    db.open(path, false);
    Names names(db);
    // What comes out has to fit the computed chances, for every loot matrix of ten different ones.
    std::vector<qlonglong> matrices;
    db.query("SELECT LootMatrixIndex FROM (SELECT DISTINCT LootMatrixIndex FROM LootMatrix) WHERE LootMatrixIndex % 67 = 1;", [&](sqlite3_stmt* s) { matrices.push_back(sqlite3_column_int64(s, 0)); });
    CHECK(matrices.size() > 5);
    int far = 0, all = 0;
    for (qlonglong m : matrices) {
        const LootRun r = run_loot(db, m, 0, 1, 20000, 7);
        for (const LootRun::Item& i : r.items) {
            const double wide = std::sqrt(std::max(i.expected * (1 - i.expected), 1e-12) / r.runs);
            ++all;
            far += std::abs(static_cast<double>(i.times) / r.runs - i.expected) > 5 * wide + 1e-4;
        }
    }
    std::printf("  %d items of %zu loot matrices, %d off\n", all, matrices.size(), far);
    CHECK(all > 100 && far == 0);
    // The same seed, the same run; coins stay in their range.
    const qlonglong matrix = 620;  // Kinga Hurl
    const LootRun a = run_loot(db, matrix, 3, 4, 5000, 1), b = run_loot(db, matrix, 3, 4, 5000, 1);
    CHECK(a.pieces == b.pieces && a.coins == b.coins && a.empty == 0 && a.items[0].times == 5000);
    const int low = one(db, "SELECT minvalue FROM CurrencyTable WHERE currencyIndex=3 AND npcminlevel=4").toInt(), high = one(db, "SELECT maxvalue FROM CurrencyTable WHERE currencyIndex=3 AND npcminlevel=4").toInt();
    CHECK(low < high && a.least_coins == low && a.most_coins == high);
    CHECK(run_loot(db, -1, 0, 1, 10, 1).empty == 10);

    SimulatorPanel panel(db, names);
    CHECK(panel.set_object(12591));
    panel.run();
    CHECK(panel.result().runs == 10000 && !panel.result().items.empty() && panel.findChild<QTreeWidget*>()->topLevelItemCount() == static_cast<int>(panel.result().items.size()));
    CHECK(!panel.set_object(6086));  // a hat drops nothing
}

static void test_bulk() {
    DbManager db;
    db.open(":memory:");
    db.exec("CREATE TABLE \"T\" (id INT32, price INT32, rate REAL, name TEXT4, flag INT_BOOL);"
            "INSERT INTO T VALUES (1, 10, 0.5, 'old hat', 1), (2, 15, NULL, 'Old shoe', 0), (3, NULL, 2, NULL, 1), (4, 2000000000, 1, 'an old, old boat', 0);");
    QUndoStack undo;
    Editor editor(db, &undo);
    auto rows = [](std::initializer_list<int64_t> ids) {
        std::vector<BulkRow> out;
        for (int64_t i : ids) out.push_back({"T", i, QString::number(i)});
        return out;
    };
    using Kind = BulkOperation::Kind;
    // Whole numbers are rounded; a row without a number stays, one given twice counts once.
    BulkPlan p = plan_bulk(db, rows({1, 2, 3, 2, 99}), "price", {Kind::Multiply, "1.5", {}, {}, {}});
    CHECK(p.changes.size() == 2 && p.unset == 1 && p.changes[0].after == 15 && p.changes[1].after == 23);  // 22.5
    CHECK(apply_bulk(editor, p, "x") && one(db, "SELECT group_concat(price) FROM T WHERE id<3") == "15,23" && undo.count() == 1);
    undo.undo();
    CHECK(one(db, "SELECT group_concat(price) FROM T WHERE id<3") == "10,15");
    p = plan_bulk(db, rows({1, 2}), "price", {Kind::Add, "-12", {}, 0, {}});
    CHECK(p.changes.size() == 2 && p.changes[0].after == 0 && p.changes[1].after == 3);
    p = plan_bulk(db, rows({1, 2, 3}), "price", {Kind::Set, "10", {}, {}, {}});
    CHECK(p.changes.size() == 2 && p.same == 1);
    p = plan_bulk(db, rows({1, 2, 3, 4}), "name", {Kind::Replace, "old", "new", {}, {}});
    CHECK(p.changes.size() == 2 && p.same == 1 && p.unset == 1 && p.changes[1].after == "an new, new boat");
    p = plan_bulk(db, rows({1, 3}), "name", {Kind::Null, {}, {}, {}, {}});
    CHECK(p.changes.size() == 1 && p.same == 1 && !p.changes[0].after.isValid());
    auto refused = [&](const char* column, const BulkOperation& op, std::initializer_list<int64_t> ids) {
        try {
            plan_bulk(db, rows(ids), column, op);
            return false;
        } catch (const DbError&) {
            return true;
        }
    };
    CHECK(refused("price", {Kind::Multiply, "2", {}, {}, {}}, {4}));       // too large for the game
    CHECK(refused("price", {Kind::Multiply, "1,500", {}, {}, {}}, {1}));   // a thousand, or one and a half?
    CHECK(refused("name", {Kind::Multiply, "2", {}, {}, {}}, {1}) && refused("price", {Kind::Replace, "1", "2", {}, {}}, {1}));
    CHECK(refused("flag", {Kind::Add, "1", {}, {}, {}}, {1}) && refused("nothing", {Kind::Null, {}, {}, {}, {}}, {1}));
    CHECK(refused("price", {Kind::Add, "1", {}, 5, 2}, {1}));

    BulkDialog dialog(editor, {{"Price", "price", rows({1, 2}), {}}}, "T");
    dialog.choose(0, {Kind::Multiply, "2", {}, {}, 25});
    CHECK(dialog.plan().changes.size() == 2 && dialog.plan().changes[1].after == 25);
    CHECK(dialog.apply() && one(db, "SELECT group_concat(price) FROM T WHERE id<3") == "20,25");
}

static void test_bulk_lists(const char* path) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("bulk.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    ListsPanel lists_panel(editor, names);
    // Every column a list offers must be there, in the list and in its table.
    for (size_t i = 0; i < lists().size(); ++i) {
        lists_panel.show_list(static_cast<int>(i));
        const auto columns = lists_panel.bulk_columns();
        CHECK(columns.size() == lists()[i].edits.size());
        for (const auto& c : columns) {
            CHECK(!c.rows.empty());
            bool there = false;
            for (const ColumnInfo& info : db.columns(c.rows.front().table)) there |= info.name == c.name;
            CHECK(there);
        }
    }
    // The prices of all hats, half as much again
    lists_panel.show_list(0);
    lists_panel.filter("Hat");
    const auto columns = lists_panel.bulk_columns();
    const BulkPlan plan = plan_bulk(db, columns[0].rows, columns[0].name, {BulkOperation::Kind::Multiply, "1.5", {}, {}, {}});
    CHECK(columns[0].title == "Price" && plan.changes.size() > 50 && apply_bulk(editor, plan, "hats"));
    CHECK(!compare(db, original).empty() && undo.count() == 1);
    undo.undo();
    CHECK(compare(db, original).empty());
    TableViewPanel tables(editor, names);
    tables.load_table("Missions");
    CHECK(tables.bulk_columns().size() == db.columns("Missions").size() && static_cast<int>(tables.bulk_columns()[0].rows.size()) == tables.model()->rowCount());
}

static void test_lists(const char* path) {
    DbManager db;
    db.open(path, false);
    QUndoStack undo;
    Editor editor(db, &undo);
    Names names(db);
    for (const ListInfo& list : lists()) {
        const ListRows rows = read_list(db, names, list);
        std::printf("  %-26s %6zu rows\n", list.title, rows.rows.size());
        CHECK(!rows.rows.empty() || list.read);  // no mission may be wrong
        for (const auto& row : rows.rows)
            if (row.size() != rows.columns.size()) { CHECK(!"a row of another length"); break; }
        if (list.chances)
            for (const auto& row : rows.rows) {
                const double chance = row.back().toDouble();
                if (!(chance >= 0 && chance <= 100)) { CHECK(!"a chance out of range"); break; }
            }
    }
    ListsPanel panel(editor, names);
    std::pair<std::string, qlonglong> opened;
    QObject::connect(&panel, &ListsPanel::open_record, [&](const std::string& t, qlonglong k) { opened = {t, k}; });
    panel.show_list(0);
    const int all = panel.rows().rowCount();
    panel.filter("1727");
    CHECK(panel.rows().rowCount() > 0 && panel.rows().rowCount() < all);
    panel.open_at(panel.rows().index(0, 3));
    CHECK(opened.first == "Objects" && opened.second == panel.rows().index(0, 0).data(Qt::UserRole).toLongLong());
    // Mission 308 gives the Thinking Hat, level 10 the owl.
    const auto hat = item_sources(db, 6086);
    CHECK(hat.size() == 1 && hat[0].table == "Missions" && hat[0].key == 308);
    const auto owl = item_sources(db, 14816);
    CHECK(owl.size() == 1 && owl[0].how == "Levels");
    for (const ItemSource& s : item_sources(db, 7068)) CHECK(s.chance <= 1);
    RecordPanel records(editor, names);
    records.reload();
    records.show_record("Missions", 308);
    auto* views = records.findChild<QTabWidget*>();
    CHECK(views->isTabVisible(3) && !views->isTabVisible(2));
    views->setCurrentIndex(3);
    CHECK(records.findChild<ChainView*>()->shown().contains(308));
    records.show_record("Objects", 6086);
    CHECK(views->isTabVisible(2) && !views->isTabVisible(3));
    views->setCurrentIndex(2);
    CHECK(records.findChild<SourcesView*>()->tree()->topLevelItemCount() == 1);

    QTemporaryDir dir;
    panel.save_csv(dir.filePath("a.csv"));
    QFile csv(dir.filePath("a.csv"));
    CHECK(csv.open(QIODevice::ReadOnly) && csv.readLine().startsWith("\xEF\xBB\xBFLOT,Name,"));
}

// How near two pictures are, in dB; 30 and more look the same. Colors only where `a` is not clear.
static double likeness(const QImage& a, const QImage& b, bool alpha) {
    if (a.isNull() || a.size() != b.size()) return 0;
    double sum = 0, n = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
            if (alpha) {
                sum += std::pow(qAlpha(p) - qAlpha(q), 2);
                ++n;
            } else if (qAlpha(p)) {
                sum += std::pow(qRed(p) - qRed(q), 2) + std::pow(qGreen(p) - qGreen(q), 2) + std::pow(qBlue(p) - qBlue(q), 2);
                n += 3;
            }
        }
    return sum == 0 ? 100 : 10 * std::log10(65025 * n / sum);
}

// A round thing with a soft edge, a shine and nothing around it
static QImage drawn(int width, int height) {
    QImage out(width, height, QImage::Format_RGBA8888);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const double u = 2.0 * x / width - 1, v = 2.0 * y / height - 1, r = std::sqrt(u * u + v * v);
            const int a = static_cast<int>(std::clamp((0.9 - r) * 6, 0.0, 1.0) * 255);
            out.setPixelColor(x, y, a ? QColor(static_cast<int>(128 + 100 * u), static_cast<int>(120 - 90 * v), static_cast<int>(200 * (1 - r) + 20), a) : QColor(0, 0, 0, 0));
        }
    return out;
}

static void test_pictures() {
    QTemporaryDir dir;
    auto put = [&](const char* name, const QByteArray& bytes) {
        QFile f(dir.filePath(name));
        CHECK(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size());
        return dir.filePath(name);
    };
    auto refused = [](const auto& step) {
        try { step(); } catch (const DbError&) { return true; }
        return false;
    };
    const QImage round = drawn(128, 128);

    // An icon: what the game reads is near to what went in
    const QByteArray icon = icon_dds(round, {128, 128});
    const DdsAbout about = about_dds(icon);
    CHECK(about.plain && about.size == QSize(128, 128) && about.format == "DXT5" && about.levels == 1 && icon.size() == 128 + 128 * 128);
    CHECK(icon.mid(8, 4) == QByteArray("\x07\x10\x08\x00", 4) && icon.mid(108, 4) == QByteArray("\x00\x10\x00\x00", 4));  // as the client's own
    const QImage back = decode_dds(icon);
    CHECK(likeness(round, back, false) > 35 && likeness(round, back, true) > 40);
    CHECK(back.pixelColor(0, 0).alpha() == 0 && back.pixelColor(64, 64).alpha() == 255);
    // The clear pixels beside the edge have its color, not black
    for (int x = 0; x < 64; ++x)
        if (back.pixelColor(x, 64).alpha() == 0 && back.pixelColor(x + 1, 64).alpha() > 0) CHECK(qAbs(back.pixelColor(x, 64).green() - back.pixelColor(x + 2, 64).green()) < 30);

    // Any size and shape: whole, in the middle, clear around it
    const QImage wide = fitted_icon(drawn(300, 100), {128, 128});
    CHECK(wide.size() == QSize(128, 128) && wide.pixelColor(64, 64).alpha() == 255 && wide.pixelColor(64, 30).alpha() == 0 && wide.pixelColor(64, 98).alpha() == 0);
    CHECK(fitted_icon(drawn(9, 9), {64, 64}).pixelColor(32, 32).alpha() == 255 && fitted_icon(drawn(1, 999), {64, 64}).size() == QSize(64, 64));
    QImage white(301, 200, QImage::Format_RGB32);
    white.fill(Qt::white);
    CHECK(fitted_icon(white, {128, 128}).pixelColor(64, 64) == QColor(Qt::white) && fitted_icon(white, {128, 128}).pixelColor(64, 5).alpha() == 0);

    // Textures: like the one they replace
    auto format = [](const char* four) {
        return lu::assets::DdsPixelFormat{32, lu::assets::DDPF_FOURCC, static_cast<uint32_t>(four[0] | four[1] << 8 | four[2] << 16 | four[3] << 24), 0, 0, 0, 0, 0};
    };
    auto made = [](int width, int height, const lu::assets::DdsPixelFormat& f, bool levels) {
        lu::assets::DdsImage blank{static_cast<uint32_t>(width), static_cast<uint32_t>(height), std::vector<uint8_t>(static_cast<size_t>(width * height) * 4, 90)};
        const auto all = levels ? dds_levels(blank) : std::vector{blank};
        const auto bytes = dds_encode(all, f);
        return QByteArray(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
    };
    const lu::assets::DdsPixelFormat plain24{32, lu::assets::DDPF_RGB, 0, 24, 0xff0000, 0xff00, 0xff, 0}, plain16{32, lu::assets::DDPF_RGB, 0, 16, 0xf800, 0x7e0, 0x1f, 0},
        plain32{32, lu::assets::DDPF_RGB | lu::assets::DDPF_ALPHAPIXELS, 0, 32, 0xff0000, 0xff00, 0xff, 0xff000000};
    const QImage opaque = solid(round);
    for (const auto& [f, name, soft, color] : {std::tuple{format("DXT1"), "DXT1", false, 28.0}, {format("DXT3"), "DXT3", true, 28.0}, {format("DXT5"), "DXT5", true, 28.0},
                                               {plain32, "32 bit", true, 90.0}, {plain24, "24 bit", false, 90.0}, {plain16, "16 bit", false, 30.0}})
        for (const bool levels : {false, true}) {
            const QByteArray old = made(64, 32, f, levels), now = texture_dds(opaque, old);
            const DdsAbout a = about_dds(now), was = about_dds(old);
            CHECK(a.format == name && a.size == QSize(64, 32) && a.levels == (levels ? 7 : 1) && a.levels == was.levels && now.size() == old.size() && now.left(128) == old.left(128));
            CHECK(texture_dds(opaque, old, {}, {}, old) == old);  // a DDS of the right kind goes in as it is
            CHECK(texture_dds(opaque, old, {}, {}, icon) == now);  // another one does not
            const QImage image = decode_dds(texture_dds(round, old, {128, 128}));
            CHECK(image.size() == QSize(128, 128) && likeness(round, image, false) > (std::string(name) == "DXT1" ? 0 : color));
            CHECK(!soft || likeness(round, image, true) > 35);
            CHECK(about_dds(texture_dds(round, old, {}, "DXT5")).format == "DXT5");
        }
    // DXT1: clear or solid
    const QImage hard = decode_dds(texture_dds(round, made(128, 128, format("DXT1"), false)));
    CHECK(!has_soft_alpha(hard) && hard.pixelColor(0, 0).alpha() == 0 && hard.pixelColor(64, 64).alpha() == 255 && has_soft_alpha(round));
    // One color stays that color
    QImage one(16, 16, QImage::Format_RGBA8888);
    for (const QColor c : {QColor(0, 0, 0), QColor(255, 255, 255), QColor(200, 30, 77), QColor(1, 128, 254)}) {
        one.fill(c);
        for (const char* f : {"DXT1", "DXT5"}) {
            const QColor d = decode_dds(texture_dds(one, made(16, 16, format(f), true))).pixelColor(5, 5);
            CHECK(qAbs(d.red() - c.red()) < 5 && qAbs(d.green() - c.green()) < 4 && qAbs(d.blue() - c.blue()) < 5 && d.alpha() == 255);
        }
    }
    QByteArray cube = made(16, 16, format("DXT1"), false);
    cube[113] = static_cast<char>(0xfe);  // six faces
    CHECK(!about_dds(cube).plain && refused([&] { texture_dds(round, cube); }) && refused([&] { texture_dds(round, "BM"); }) && about_dds("DDS ").format.isEmpty());

    // Only the colors: alpha as it was. And what is clear all over is written so that it can be seen
    QImage clear = opaque;
    for (int y = 0; y < clear.height(); ++y)
        for (int x = 3; x < clear.width() * 4; x += 4) clear.scanLine(y)[x] = 0;
    CHECK(for_saving(clear) == opaque && for_saving(round) == round && has_alpha(clear) && !has_alpha(opaque));
    CHECK(with_alpha_of(opaque, clear) == clear && alpha_only(round).pixelColor(64, 64) == QColor(Qt::white));
    // Clear parts that a drawing program left black
    const QImage full = filled(round);
    CHECK(needs_filling(round) && !needs_filling(full) && !needs_filling(clear) && !needs_filling(opaque));
    CHECK(full.pixelColor(0, 64).alpha() == 0 && full.pixelColor(0, 64).green() > 60 && full.pixelColor(64, 64) == round.pixelColor(64, 64));

    // Files
    for (const char* kind : {"PNG", "BMP", "JPG"}) {
        const QString path = dir.filePath(QString("p.") + kind);
        CHECK((kind == std::string("PNG") ? round : opaque).save(path, kind));
        CHECK(likeness(kind == std::string("PNG") ? round : opaque, open_picture(path), false) > 25);
    }
    CHECK(open_picture(dir.filePath("p.PNG")) == round);
    CHECK(open_picture(put("p.dds", icon)) == back);
    // TGA, 2 x 2, blue green / red clear: from the bottom, from the top, packed, with a palette
    auto tga = [](std::initializer_list<int> head, const QByteArray& body) {
        QByteArray out;
        for (int h : head) out += static_cast<char>(h);
        return out + body;
    };
    const QByteArray b("\xff\0\0\xff", 4), g("\0\xff\0\xff", 4), r("\0\0\xff\xff", 4), none("\x05\x06\x07\0", 4);
    for (const QByteArray& file : {tga({0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 32, 8}, r + none + b + g), tga({0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 32, 0x28}, b + g + r + none),
                                   tga({0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 32, 0x28}, QByteArray("\x80", 1) + b + QByteArray("\x02", 1) + g + r + none),
                                   tga({0, 1, 1, 0, 0, 4, 0, 32, 0, 0, 0, 0, 2, 0, 2, 0, 8, 0x28}, b + g + r + none + QByteArray("\0\1\2\3", 4))}) {
        const QImage t = open_picture(put("p.tga", file));
        CHECK(t.size() == QSize(2, 2) && t.pixelColor(0, 0) == QColor(Qt::blue) && t.pixelColor(1, 0) == QColor(0, 255, 0) && t.pixelColor(0, 1) == QColor(Qt::red) && t.pixelColor(1, 1).alpha() == 0);
        for (qsizetype n = 0; n < file.size(); ++n) CHECK(refused([&] { open_picture(put("bad.tga", file.left(n))); }));
    }
    const QImage run = open_picture(put("p.tga", tga({0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 200, 0, 1, 0, 24, 0x20}, QByteArray("\xff\1\2\3\xc7\4\5\6", 8))));
    CHECK(run.pixelColor(127, 0) == QColor(3, 2, 1) && run.pixelColor(128, 0) == QColor(6, 5, 4) && run.pixelColor(199, 0) == QColor(6, 5, 4));
    CHECK(refused([&] { open_picture(put("p.txt", "hello")); }) && refused([&] { open_picture(dir.filePath("none.png")); }));
}

// In a small client of its own, never in the one that `res` is
static void test_new_pictures(const char* path, const char* res) {
    QTemporaryDir dir;
    const std::string copy = dir.filePath("p.sqlite").toStdString(), original = dir.filePath("original.sqlite").toStdString();
    CHECK(QFile::copy(path, QString::fromStdString(copy)));
    QFile::setPermissions(QString::fromStdString(copy), QFile::ReadOwner | QFile::WriteOwner);
    const QString own = dir.filePath("res");
    CHECK(QDir().mkpath(own + "/mesh/env") && QDir().mkpath(own + "/textures/ui"));
    // Folders that get empty are removed, and without textures/ this would be no client any more
    for (const char* name : {"/mesh/a.txt", "/textures/a.txt"}) CHECK(QFile(own + name).open(QIODevice::WriteOnly));
    QCoreApplication::setOrganizationName("tests");
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir.path());
    remember_res_folder(own);
    if (res_folder(copy) != QDir(own).canonicalPath()) {
        CHECK(false);
        return;
    }
    DbManager db;
    db.open(copy);
    db.copy_to(original);
    QUndoStack undo;
    Editor editor(db, &undo);
    QString failed;
    QObject::connect(&editor, &Editor::failed, [&](const QString& m) { failed = m; });
    Names names(db);
    auto get = [](const QString& file) {
        QFile f(file);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)");
    };

    // The columns that name icons really do: nearly every number is one of Icons
    int columns = 0;
    for (const Relation& r : relations()) {
        if (!names_icon(r.table, r.column) || !db.has_table(r.table)) continue;
        ++columns;
        const std::string t = r.table, c = r.column;
        const double all = db.first("SELECT COUNT(DISTINCT " + c + ") FROM " + t + " WHERE " + c + ">0;").toDouble();
        const double known = db.first("SELECT COUNT(DISTINCT " + c + ") FROM " + t + " WHERE " + c + " IN (SELECT IconID FROM Icons);").toDouble();
        CHECK(all > 0 && known >= all * 0.8);
    }
    CHECK(columns == 11 && !names_icon("mapIcon", "iconID") && !names_icon("mapIcon", "iconState") && !names_icon("Objects", "id"));

    // The jetpack gets another icon
    const int64_t look = db.first("SELECT r.rowid FROM ComponentsRegistry c JOIN RenderComponent r ON r.id=c.component_id WHERE c.id=1727 AND c.component_type=2;").toLongLong();
    CHECK(look > 0 && icon_file(db, "RenderComponent", look, "IconID").isEmpty());  // not in this small client
    const QImage round = drawn(200, 100);
    CHECK(round.save(dir.filePath("My jet-pack (new).png")));
    PictureDialog dialog(db, "RenderComponent", look, "IconID");
    CHECK(dialog.dds().isEmpty() && !dialog.open(dir.filePath("none.png")) && dialog.open(dir.filePath("My jet-pack (new).png")));
    CHECK(dialog.name() == "My_jet-pack_new" && about_dds(dialog.dds()).size == QSize(128, 128));
    dialog.set_size({64, 64});
    CHECK(about_dds(dialog.dds()).size == QSize(64, 64));
    qlonglong id = 0;
    const qlonglong last = db.first("SELECT MAX(IconID) FROM Icons;").toLongLong();
    CHECK(editor.run("New picture", [&](Batch& b) { id = new_icon(b, "RenderComponent", look, "IconID", dialog.name(), dialog.dds()); }) && undo.count() == 1);
    const QString file = own + "/textures/ui/mods/My_jet-pack_new.dds", stored = "..\\..\\textures\\ui\\mods\\My_jet-pack_new.dds";
    CHECK(id == last + 1 && get(file) == dialog.dds() && get(icon_file(db, "RenderComponent", look, "IconID")) == dialog.dds());
    CHECK(db.first("SELECT IconPath FROM Icons WHERE IconID=?;", {id}).toString() == stored);
    CHECK(db.first("SELECT icon_asset FROM RenderComponent WHERE rowid=?;", {static_cast<qlonglong>(look)}).toString() == stored);
    CHECK(db.first("SELECT IconID FROM RenderComponent WHERE rowid=?;", {static_cast<qlonglong>(look)}).toLongLong() == id);
    CHECK(free_icon_name(own, "my_jet-pack_NEW") == "my_jet-pack_NEW_2" && free_icon_name(own, "../../con") == "con_2" && free_icon_name(own, "...") == "icon");
    // Nothing is done by half
    const int rows = db.first("SELECT COUNT(*) FROM Icons;").toInt();
    for (const char* name : {"", "a b", "../x", "My_jet-pack_new"})
        CHECK(!editor.run("x", [&](Batch& b) { new_icon(b, "RenderComponent", look, "IconID", name, dialog.dds()); }));
    CHECK(!editor.run("x", [&](Batch& b) { new_icon(b, "Icons", 1, "IconID", "y", dialog.dds()); }));
    CHECK(!editor.run("x", [&](Batch& b) { new_icon(b, "RenderComponent", -5, "IconID", "z", dialog.dds()); }) && !failed.isEmpty());
    CHECK(db.first("SELECT COUNT(*) FROM Icons;").toInt() == rows && get(own + "/textures/ui/mods/z.dds") == "(none)" && undo.count() == 1);
    {   // The form shows it
        FormPanel form(editor, names);
        form.show_record("Objects", 1727);
        const auto labels = form.findChildren<QLabel*>();
        CHECK(std::any_of(labels.begin(), labels.end(), [](const QLabel* l) { return !l->pixmap().isNull(); }));
        const auto buttons = form.findChildren<QPushButton*>();
        CHECK(std::count_if(buttons.begin(), buttons.end(), [](const QPushButton* b) { return b->text() == "New picture…"; }) == 1);
        form.show_record("Missions", 1732);
    }
    undo.undo();
    CHECK(get(file) == "(none)" && !QDir(own + "/textures/ui/mods").exists() && compare(db, original).empty());
    undo.redo();
    CHECK(get(file) == dialog.dds() && !icon_file(db, "RenderComponent", look, "IconID").isEmpty());
    undo.undo();
    if (!res) return;

    // The texture of two signs
    const QString client = QString::fromUtf8(res), texture = "256x256_faction_logo_paradox_sign.dds";
    for (const char* name : {"env_nim_ns_paradox-sign.nif", "env_nim_paradox_faction_station_sign.nif", "env_nim_ns_venture-sign.nif", "256x256_faction_logo_paradox_sign.dds"})
        CHECK(QFile::copy(client_file(client, QString("mesh/env/") + name), own + "/mesh/env/" + name));
    const QString sign = own + "/mesh/env/env_nim_ns_paradox-sign.nif", place = own + "/mesh/env/" + texture;
    const auto list = textures_of(sign);
    CHECK(list.size() == 1 && list[0].name.compare(texture, Qt::CaseInsensitive) == 0 && list[0].picture.size() == QSize(256, 256) && list[0].about.levels == 9 && list[0].about.format == "DXT5");
    CHECK(textures_of(own + "/mesh/env/env_nim_ns_venture-sign.nif").at(0).file.isEmpty() && textures_of(place).empty());
    const QByteArray was = get(place);
    QElapsedTimer clock;
    clock.start();
    PictureDialog replace(list.at(0));
    CHECK(replace.open(dir.filePath("My jet-pack (new).png")) && replace.message().contains("stretched"));
    const QByteArray now = replace.dds();
    std::printf("  picture of 256 x 256 with its levels in %lld ms\n", clock.elapsed());
    CHECK(now.size() == was.size() && now.left(28) == was.left(28) && now != was && about_dds(now).levels == 9);
    replace.set_format("DXT1");
    CHECK(about_dds(replace.dds()).format == "DXT1" && replace.message().contains("DXT5"));
    CHECK(models_with(own, list.at(0).file) == QStringList({"mesh/env/env_nim_ns_paradox-sign.nif", "mesh/env/env_nim_paradox_faction_station_sign.nif"}));
    CHECK(models_with(own, list.at(0).file, [](int done, int) { return done < 1; }).size() <= 1);

    // In the preview, which shows the new one
    editor.set("RenderComponent", look, "render_asset", "mesh\\\\env\\\\env_nim_ns_paradox-sign.nif");
    PreviewView preview(db);
    preview.add_textures(editor);
    preview.show_object(1727);
    CHECK(preview.textures()->textures().size() == 1 && preview.textures()->message().contains("256 × 256, DXT5, 9 mip levels"));
    preview.textures()->look_for_others();
    CHECK(preview.textures()->message().contains("1 other model has"));
    CHECK(editor.run("Replace", [&](Batch& b) { replace_texture(b, list.at(0).file, now); }) && get(place) == now);
    preview.files_changed();
    preview.show_object(1727);
    CHECK(preview.textures()->textures().at(0).picture == decode_dds(now));
    undo.undo();
    CHECK(get(place) == was);
    CHECK(!editor.run("x", [&](Batch& b) { replace_texture(b, dir.filePath("p.sqlite"), now); }));
    undo.undo();
    CHECK(compare(db, original).empty());

    // The game's own icons stay as they look when they are made again
    int tried = 0;
    double worst = 100;
    std::vector<QString> paths;
    db.query("SELECT IconPath FROM Icons WHERE IconID<4000 ORDER BY IconID;", [&](sqlite3_stmt* s) { paths.push_back(db.text(s, 0)); });
    for (size_t i = 0; i < paths.size(); i += 131) {
        const QByteArray dds = get(client_file(client, paths[i]));
        const QImage picture = decode_dds(dds);
        if (picture.isNull() || picture.width() > 256) continue;
        ++tried;
        const QImage again = decode_dds(icon_dds(picture, picture.size()));
        worst = std::min({worst, likeness(picture, again, false), likeness(picture, again, true)});
    }
    std::printf("  pictures: %d icons of the client made again, the worst at %.1f dB\n", tried, worst);
    CHECK(tried > 10 && worst > 30);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    test_table_edits();
    test_open();
    test_rows();
    test_compare();
    test_merge();
    test_package();
    test_skill_numbers();
    test_mod_list();
    test_mods_in_database();
    test_migration();
    test_zip_and_mods();
    test_package_files();
    test_unpack();
    test_locale();
    test_encodings();
    test_relations();
    test_column_help();
    test_chances();
    test_missions();
    test_outline();
    test_map_directions();
    test_bulk();
    test_client_files();
    test_pictures();
    test_lua();
    test_scripts();
    if (argc > 1) {
        test_real(argv[1]);
        test_column_help_real(argv[1]);
        test_loot(argv[1]);
        test_merge_real(argv[1]);
        test_missing(argv[1], argc > 2 ? argv[2] : nullptr);
        test_records(argv[1]);
        test_npc(argv[1]);
        test_enemy(argv[1]);
        test_item_set(argv[1]);
        test_activity(argv[1]);
        test_property(argv[1]);
        test_zone(argv[1], argc > 2 ? argv[2] : nullptr);
        if (argc > 2) test_places(argv[1], argv[2]);
        test_publish_check(argv[1]);
        test_animations(argv[1], argc > 2 ? argv[2] : nullptr);
        test_levels(argv[1]);
        test_loot_run(argv[1]);
        test_bulk_lists(argv[1]);
        test_all_new_numbers(argv[1]);
        test_lists(argv[1]);
        if (argc > 2) test_client_scripts(argv[1], argv[2]);
        if (argc > 2) test_minifig(argv[1], argv[2]);
        test_new_pictures(argv[1], argc > 2 ? argv[2] : nullptr);
    }
    std::printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures != 0;
}
