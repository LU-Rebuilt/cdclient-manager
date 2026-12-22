// Tests for the database part. With a path to a CDClient SQLite file, also adds every relation
// of its diagram to a copy.
#include "db_manager.h"
#include "schema_patcher.h"
#include "sysdiagrams_decoder.h"
#include "table_model.h"

#include "loot/loot_panel.h"
#include "loot/object_loot_panel.h"
#include "loot/vendor_panel.h"

#include <QApplication>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTreeWidget>
#include <QTemporaryDir>
#include <QFile>
#include <cstdio>

using namespace cdclient_manager;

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
    TableModel model(db, &undo);
    QString error;
    QObject::connect(&model, &TableModel::edit_error, [&](const QString& m) { error = m; });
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
        TableModel model(db, &undo);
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

    LootPanel loot(db, &undo);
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
    CHECK(rows->item(0, 3)->text() == one(db, "SELECT minToDrop" + where).toString());

    ObjectLootPanel objects(db, &undo);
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

    VendorPanel vendors(db, &undo);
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

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    test_table_edits();
    test_encodings();
    test_relations();
    if (argc > 1) {
        test_real(argv[1]);
        test_loot(argv[1]);
    }
    std::printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures != 0;
}
