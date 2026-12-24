#include "db_manager.h"

#include <QFileInfo>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace resource_manager {

DbManager::~DbManager() {
    close();
}

void DbManager::open(const std::string& path, bool working) {
    // The open database stays open if this one is not a database.
    sqlite3* opened = nullptr;
    int rc = sqlite3_open(path.c_str(), &opened);
    if (rc == SQLITE_OK) rc = sqlite3_exec(opened, "SELECT COUNT(*) FROM sqlite_master;", nullptr, nullptr, nullptr);
    if (rc != SQLITE_OK) {
        const std::string message = sqlite3_errmsg(opened);
        sqlite3_close(opened);
        throw DbError("Could not open " + path + ": " + message);
    }
    close();
    db_ = opened;
    path_ = path;
    if (working) {
        exec("PRAGMA foreign_keys = ON;");  // SQLite's default is off
        exec("PRAGMA journal_mode = WAL;");
    }

    // Object names have letters such as Ø in every client.
    is_1252_ = false;
    if (!has_table("Objects")) return;
    bool other = false;
    query("SELECT name FROM Objects;", [&](sqlite3_stmt* s) {
        const auto* bytes = reinterpret_cast<const char*>(sqlite3_column_text(s, 0));
        if (!bytes) return;
        other |= !QByteArrayView(bytes, sqlite3_column_bytes(s, 0)).isValidUtf8();
    });
    is_1252_ = other;
}

void DbManager::close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
        path_.clear();
    }
}

void DbManager::exec(const std::string& sql) {
    char* errmsg = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        std::string msg = errmsg ? errmsg : "unknown error";
        sqlite3_free(errmsg);
        throw DbError("exec: " + msg + "\nSQL: " + sql);
    }
}

std::string DbManager::quoted(const std::string& name) {
    std::string out = "\"";
    for (char c : name) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + '"';
}

static constexpr char16_t kHigh1252[32] = {  // 0x80-0x9F; the five unused codes stay as they are
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
    0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
    0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};

QByteArray DbManager::to_1252(const QString& text) {
    QByteArray out;
    for (QChar c : text) {
        const char16_t u = c.unicode();
        const auto* high = std::find(std::begin(kHigh1252), std::end(kHigh1252), u);
        if (high != std::end(kHigh1252)) out += static_cast<char>(0x80 + (high - kHigh1252));
        else if (u < 0x100) out += static_cast<char>(u);
        else throw DbError("The game's text cannot hold the character \"" + QString(c).toStdString() + "\".");
    }
    return out;
}

std::string DbManager::encoded(const QString& text) const {
    return is_1252_ ? to_1252(text).toStdString() : text.toStdString();
}

QString DbManager::text(sqlite3_stmt* s, int column) const {
    const auto* bytes = reinterpret_cast<const char*>(sqlite3_column_text(s, column));
    if (!bytes) return {};
    const QByteArrayView view(bytes, sqlite3_column_bytes(s, column));
    if (!is_1252_) return QString::fromUtf8(view);
    QString out = QString::fromLatin1(view);
    for (QChar& c : out)
        if (c.unicode() >= 0x80 && c.unicode() < 0xA0) c = QChar(kHigh1252[c.unicode() - 0x80]);
    return out;
}

static sqlite3_stmt* prepare(sqlite3* db, const std::string& sql, const std::vector<QVariant>& values, bool is_1252) {
    std::vector<QByteArray> texts(values.size());
    for (size_t i = 0; i < values.size(); ++i)
        if (values[i].typeId() == QMetaType::QString)
            texts[i] = is_1252 ? DbManager::to_1252(values[i].toString()) : values[i].toString().toUtf8();

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        throw DbError(std::string("prepare: ") + sqlite3_errmsg(db) + "\nSQL: " + sql);
    for (size_t i = 0; i < values.size(); ++i) {
        const QVariant& v = values[i];
        const int n = static_cast<int>(i) + 1;
        switch (v.typeId()) {
            case QMetaType::UnknownType: sqlite3_bind_null(stmt, n); break;
            case QMetaType::Bool:
            case QMetaType::Int:
            case QMetaType::LongLong: sqlite3_bind_int64(stmt, n, v.toLongLong()); break;
            case QMetaType::Double: sqlite3_bind_double(stmt, n, v.toDouble()); break;
            case QMetaType::QByteArray: {
                const QByteArray blob = v.toByteArray();
                sqlite3_bind_blob(stmt, n, blob.constData(), static_cast<int>(blob.size()), SQLITE_TRANSIENT);
                break;
            }
            default:
                sqlite3_bind_text(stmt, n, texts[i].constData(), static_cast<int>(texts[i].size()), SQLITE_TRANSIENT);
        }
    }
    return stmt;
}

int DbManager::run(const std::string& sql, const std::vector<QVariant>& values) {
    sqlite3_stmt* stmt = prepare(db_, sql, values, is_1252_);
    const int rc = sqlite3_step(stmt);
    const std::string error = sqlite3_errmsg(db_);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW) throw DbError(error);
    return sqlite3_changes(db_);
}

int DbManager::query(const std::string& sql,
                     std::function<void(sqlite3_stmt*)> row_cb,
                     const std::vector<QVariant>& values) {
    sqlite3_stmt* stmt = prepare(db_, sql, values, is_1252_);
    int rc;

    int rows = 0;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        row_cb(stmt);
        ++rows;
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE)
        throw DbError(std::string("step: ") + sqlite3_errmsg(db_));
    return rows;
}

std::vector<std::string> DbManager::table_names() {
    std::vector<std::string> names;
    query(
        "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name;",
        [&](sqlite3_stmt* s) {
            names.emplace_back(
                reinterpret_cast<const char*>(sqlite3_column_text(s, 0)));
        });
    return names;
}

std::vector<std::string> DbManager::column_names(const std::string& table) {
    std::vector<std::string> cols;
    query("PRAGMA table_info(" + quoted(table) + ");",
          [&](sqlite3_stmt* s) {
              cols.emplace_back(
                  reinterpret_cast<const char*>(sqlite3_column_text(s, 1)));
          });
    return cols;
}

std::vector<ColumnInfo> DbManager::columns(const std::string& table) {
    std::vector<ColumnInfo> out;
    query("PRAGMA table_info(" + quoted(table) + ");", [&](sqlite3_stmt* s) {
        using Kind = ColumnInfo::Kind;
        const QString type = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s, 2))).toUpper();
        out.push_back({reinterpret_cast<const char*>(sqlite3_column_text(s, 1)),
                       type.contains("INT") ? Kind::Integer : type.contains("REAL") ? Kind::Real
                       : type.contains("TEXT") ? Kind::Text : Kind::Other,
                       type.contains("BOOL") ? ColumnInfo::Size::Bool : type.contains("64") || type.contains("BIG")
                       ? ColumnInfo::Size::Int64 : ColumnInfo::Size::Int32});
    });
    return out;
}

bool DbManager::has_table(const std::string& table) {
    return first("SELECT 1 FROM sqlite_master WHERE type='table' AND name=?;", {QString::fromStdString(table)}).isValid();
}

QVariant DbManager::value(sqlite3_stmt* s, int i) const {
    switch (sqlite3_column_type(s, i)) {
        case SQLITE_NULL: return {};
        case SQLITE_INTEGER: return static_cast<qlonglong>(sqlite3_column_int64(s, i));
        case SQLITE_FLOAT: return sqlite3_column_double(s, i);
        case SQLITE_BLOB: return QByteArray(static_cast<const char*>(sqlite3_column_blob(s, i)), sqlite3_column_bytes(s, i));
        default: return text(s, i);
    }
}

RowValues DbManager::row(const std::string& table, int64_t rowid) {
    RowValues out;
    query("SELECT * FROM " + quoted(table) + " WHERE rowid=?;", [&](sqlite3_stmt* s) {
        for (int i = 0; i < sqlite3_column_count(s); ++i) out.emplace_back(sqlite3_column_name(s, i), value(s, i));
    }, {static_cast<qlonglong>(rowid)});
    return out;
}

QVariant DbManager::first(const std::string& sql, const std::vector<QVariant>& values) {
    QVariant out;
    bool done = false;
    query(sql, [&](sqlite3_stmt* s) {
        if (!done) out = value(s, 0);
        done = true;
    }, values);
    return out;
}

// The fewest digits that give the same number again. FDB numbers are 32-bit floats.
static QString number_text(double value) {
    const bool is_float = static_cast<double>(static_cast<float>(value)) == value;
    for (int digits = 6; digits < 17; ++digits) {
        const QString text = QString::number(value, 'g', digits);
        if (is_float ? text.toFloat() == static_cast<float>(value) : text.toDouble() == value) return text;
    }
    return QString::number(value, 'g', 17);
}

QString DbManager::display(const QVariant& v) {
    if (v.typeId() == QMetaType::Double) return number_text(v.toDouble());
    if (v.typeId() == QMetaType::QByteArray) return QString("(%1 bytes)").arg(v.toByteArray().size());
    return v.toString();
}

QVariant DbManager::from_text(const ColumnInfo& column, const QString& text) {
    if (column.kind != ColumnInfo::Kind::Integer && column.kind != ColumnInfo::Kind::Real) return text;
    const QString number = text.trimmed();
    if (number.isEmpty()) return {};
    // What the .fdb can hold
    const bool whole = column.kind == ColumnInfo::Kind::Integer;
    bool ok = false;
    QVariant out;
    QString want = "a number";
    if (whole) {
        const qlonglong v = number.toLongLong(&ok);
        if (column.size == ColumnInfo::Size::Bool) {
            want = "0 or 1";
            ok = ok && (v == 0 || v == 1);
        } else if (column.size == ColumnInfo::Size::Int32) {
            want = "a whole number up to 2147483647";
            ok = ok && v >= std::numeric_limits<int32_t>::min() && v <= std::numeric_limits<int32_t>::max();
        } else {
            want = "a whole number";
        }
        out = v;
    } else {
        const double v = number.toDouble(&ok);
        ok = ok && std::isfinite(static_cast<float>(v));
        out = v;
    }
    if (!ok) throw DbError(QString("\"%1\" does not fit: %2 takes %3. It was not changed.")
        .arg(text, QString::fromStdString(column.name), want).toStdString());
    return out;
}

std::string DbManager::backup_path(const std::string& path) {
    const QFileInfo f(QString::fromStdString(path));
    return (f.path() + "/" + f.completeBaseName() + ".before-edits.sqlite").toStdString();
}

void DbManager::copy_to(const std::string& path) {
    sqlite3* to = nullptr;
    int rc = sqlite3_open(path.c_str(), &to);
    if (rc == SQLITE_OK) {
        if (sqlite3_backup* b = sqlite3_backup_init(to, "main", db_, "main")) {
            sqlite3_backup_step(b, -1);
            sqlite3_backup_finish(b);
        }
        rc = sqlite3_errcode(to);
    }
    const std::string error = sqlite3_errmsg(to);
    sqlite3_close(to);
    if (rc != SQLITE_OK) throw DbError("Could not write " + path + ": " + error);
}

void DbManager::begin()    { exec("BEGIN;"); }
void DbManager::commit()   { exec("COMMIT;"); }
void DbManager::rollback() { exec("ROLLBACK;"); }

} // namespace resource_manager
