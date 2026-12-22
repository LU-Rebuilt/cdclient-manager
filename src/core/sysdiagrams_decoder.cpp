#include "sysdiagrams_decoder.h"
#include "schema_patcher.h"

#include <sqlite3.h>
#include <cstring>
#include <regex>
#include <algorithm>
#include <sstream>

namespace cdclient_manager {

// ---------------------------------------------------------------------------
// Minimal OLE2 / CFB reader — just enough to extract named streams.
// Reference: MS-CFB spec (Compound File Binary Format).
// ---------------------------------------------------------------------------

namespace ole2 {

static constexpr uint32_t FREESECT   = 0xFFFFFFFF;
static constexpr uint32_t ENDOFCHAIN = 0xFFFFFFFE;
static constexpr uint32_t DIFSECT    = 0xFFFFFFFC;

struct Header {
    uint32_t sector_size;       // bytes per sector (512 for V3, 4096 for V4)
    uint32_t mini_sector_size;  // bytes per mini-sector (always 64)
    uint32_t fat_sectors;       // number of FAT sectors
    uint32_t first_dir_sector;
    uint32_t mini_stream_cutoff; // streams < this go in the mini-stream (4096)
    uint32_t first_minifat_sector;
    uint32_t minifat_sectors;
    uint32_t first_difat_sector;
    uint32_t difat_sectors;
    std::vector<uint32_t> difat; // first 109 FAT sector locations
};

struct DirEntry {
    std::string name;       // UTF-16-LE → UTF-8
    uint8_t  obj_type;      // 0=empty, 1=storage, 2=stream, 5=root
    uint32_t child;
    uint32_t sibling_left;
    uint32_t sibling_right;
    uint32_t start_sector;
    uint64_t size;
};

struct Cfb {
    std::vector<uint8_t> data;
    Header hdr;
    std::vector<uint32_t> fat;
    std::vector<uint32_t> minifat;
    std::vector<DirEntry> dir;
    std::vector<uint8_t>  mini_stream;
};

static uint32_t read32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1])<<8) | (uint32_t(p[2])<<16) | (uint32_t(p[3])<<24);
}
static uint64_t read64(const uint8_t* p) {
    return uint64_t(read32(p)) | (uint64_t(read32(p+4))<<32);
}

static std::string u16le_to_utf8(const uint8_t* p, int len_bytes) {
    std::string out;
    for (int i = 0; i+1 < len_bytes; i += 2) {
        uint16_t ch = uint16_t(p[i]) | (uint16_t(p[i+1])<<8);
        if (ch == 0) break;
        if (ch < 0x80)         { out += char(ch); }
        else if (ch < 0x800)   { out += char(0xC0|(ch>>6)); out += char(0x80|(ch&0x3F)); }
        else                   { out += char(0xE0|(ch>>12)); out += char(0x80|((ch>>6)&0x3F)); out += char(0x80|(ch&0x3F)); }
    }
    return out;
}

// Read a sector's raw bytes.
static std::vector<uint8_t> read_sector(const Cfb& cfb, uint32_t sec) {
    uint64_t off = (uint64_t(sec) + 1) * cfb.hdr.sector_size;
    if (off + cfb.hdr.sector_size > cfb.data.size()) return {};
    return std::vector<uint8_t>(cfb.data.begin()+off, cfb.data.begin()+off+cfb.hdr.sector_size);
}

// Follow the FAT chain starting at `start`, return concatenated sector data.
static std::vector<uint8_t> read_chain(const Cfb& cfb, uint32_t start, uint64_t size) {
    std::vector<uint8_t> out;
    uint32_t sec = start;
    while (sec != ENDOFCHAIN && sec != FREESECT && sec < 0xFFFFFFF0) {
        auto s = read_sector(cfb, sec);
        out.insert(out.end(), s.begin(), s.end());
        if (sec >= cfb.fat.size()) break;
        sec = cfb.fat[sec];
    }
    if (size && out.size() > size) out.resize(size);
    return out;
}

// Follow the mini-FAT chain, return concatenated mini-sector data.
static std::vector<uint8_t> read_mini_chain(const Cfb& cfb, uint32_t start, uint64_t size) {
    std::vector<uint8_t> out;
    uint32_t msec = start;
    while (msec != ENDOFCHAIN && msec != FREESECT && msec < 0xFFFFFFF0) {
        uint64_t off = uint64_t(msec) * cfb.hdr.mini_sector_size;
        if (off + cfb.hdr.mini_sector_size > cfb.mini_stream.size()) break;
        out.insert(out.end(),
                   cfb.mini_stream.begin()+off,
                   cfb.mini_stream.begin()+off+cfb.hdr.mini_sector_size);
        if (msec >= cfb.minifat.size()) break;
        msec = cfb.minifat[msec];
    }
    if (size && out.size() > size) out.resize(size);
    return out;
}

// Parse the CFB header and build FAT, MiniFAT, directory.
static bool parse(Cfb& cfb, const std::vector<uint8_t>& raw) {
    cfb.data = raw;
    if (raw.size() < 512) return false;
    // Magic: D0 CF 11 E0 A1 B1 1A E1
    if (raw[0]!=0xD0||raw[1]!=0xCF||raw[2]!=0x11||raw[3]!=0xE0) return false;

    uint16_t sector_size_pow = uint16_t(raw[30]) | (uint16_t(raw[31])<<8);
    cfb.hdr.sector_size       = 1u << sector_size_pow;
    cfb.hdr.mini_sector_size  = 1u << (uint16_t(raw[32])|(uint16_t(raw[33])<<8));
    cfb.hdr.fat_sectors       = read32(raw.data()+44);
    cfb.hdr.first_dir_sector  = read32(raw.data()+48);
    cfb.hdr.mini_stream_cutoff= read32(raw.data()+56);
    cfb.hdr.first_minifat_sector = read32(raw.data()+60);
    cfb.hdr.minifat_sectors   = read32(raw.data()+64);
    cfb.hdr.first_difat_sector= read32(raw.data()+68);
    cfb.hdr.difat_sectors     = read32(raw.data()+72);

    // First 109 DIFAT entries at offset 76
    for (int i = 0; i < 109; ++i)
        cfb.hdr.difat.push_back(read32(raw.data()+76+i*4));

    // Build FAT from DIFAT
    for (uint32_t fat_sec : cfb.hdr.difat) {
        if (fat_sec == FREESECT || fat_sec >= 0xFFFFFFF0) continue;
        auto s = read_sector(cfb, fat_sec);
        for (size_t i = 0; i+3 < s.size(); i += 4)
            cfb.fat.push_back(read32(s.data()+i));
    }

    // Build MiniFAT
    {
        uint32_t sec = cfb.hdr.first_minifat_sector;
        while (sec != ENDOFCHAIN && sec != FREESECT && sec < 0xFFFFFFF0) {
            auto s = read_sector(cfb, sec);
            for (size_t i = 0; i+3 < s.size(); i += 4)
                cfb.minifat.push_back(read32(s.data()+i));
            if (sec >= cfb.fat.size()) break;
            sec = cfb.fat[sec];
        }
    }

    // Parse directory
    auto dir_data = read_chain(cfb, cfb.hdr.first_dir_sector, 0);
    for (size_t i = 0; i+127 < dir_data.size(); i += 128) {
        const uint8_t* e = dir_data.data() + i;
        DirEntry de;
        uint16_t name_len = uint16_t(e[64])|(uint16_t(e[65])<<8);
        de.name         = u16le_to_utf8(e, std::min<int>(name_len, 62));
        de.obj_type     = e[66];
        de.sibling_left = read32(e+68);
        de.sibling_right= read32(e+72);
        de.child        = read32(e+76);
        de.start_sector = read32(e+116);
        de.size         = read64(e+120);
        cfb.dir.push_back(de);
    }

    // Build mini-stream from root entry (dir[0])
    if (!cfb.dir.empty() && cfb.dir[0].start_sector != ENDOFCHAIN)
        cfb.mini_stream = read_chain(cfb, cfb.dir[0].start_sector, cfb.dir[0].size);

    return true;
}

// Find a stream by name; returns its data or empty vector.
static std::vector<uint8_t> get_stream(const Cfb& cfb, const std::string& name) {
    for (const auto& de : cfb.dir) {
        if (de.obj_type == 2 && de.name == name) {
            if (de.size < cfb.hdr.mini_stream_cutoff && !cfb.mini_stream.empty())
                return read_mini_chain(cfb, de.start_sector, de.size);
            else
                return read_chain(cfb, de.start_sector, de.size);
        }
    }
    return {};
}

} // namespace ole2

// ---------------------------------------------------------------------------
// Base64 decoder (standard alphabet, ignores whitespace)
// ---------------------------------------------------------------------------

static std::vector<uint8_t> base64_decode(const std::string& s) {
    static const int8_t kTable[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
    };
    std::vector<uint8_t> out;
    out.reserve(s.size() * 3 / 4);
    uint32_t buf = 0;
    int bits = 0;
    for (unsigned char c : s) {
        if (c == '=') break;
        if (c > 127 || kTable[c] < 0) continue;
        buf = (buf << 6) | uint8_t(kTable[c]);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(uint8_t(buf >> bits));
            buf &= (1u << bits) - 1;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Extract FK relationships from the 'f' stream (ASCII text).
// ---------------------------------------------------------------------------

static std::vector<FkRelationship> parse_f_stream(const std::vector<uint8_t>& f_data) {
    // The stream is binary but FK strings are stored as plain ASCII:
    // "Relationship 'FK_name' between 'Parent' and 'Child'"
    std::string text(f_data.begin(), f_data.end());
    std::vector<FkRelationship> fks;
    std::regex pat(R"(Relationship '(FK_[^']+)' between '([^']+)' and '([^']+)')");
    auto begin = std::sregex_iterator(text.begin(), text.end(), pat);
    for (auto it = begin; it != std::sregex_iterator{}; ++it) {
        FkRelationship fk;
        fk.fk_name = (*it)[1];
        fk.parent  = (*it)[2];
        fk.child   = (*it)[3];
        fks.push_back(std::move(fk));
    }
    // Deduplicate (same FK can appear multiple times in the stream)
    std::sort(fks.begin(), fks.end(), [](const auto& a, const auto& b){
        return a.fk_name < b.fk_name; });
    fks.erase(std::unique(fks.begin(), fks.end(), [](const auto& a, const auto& b){
        return a.fk_name == b.fk_name; }), fks.end());
    return fks;
}

// ---------------------------------------------------------------------------
// Extract table layout positions from the 'o' stream.
// Each record starts with magic 0x12344321, followed by:
//   +4:  int32 (flags)
//   +8:  int32 X position (SSMS diagram units)
//   +12: int32 Y position
//   +16: magic2 0x12345678
//   +28: UTF-16-LE null-terminated table name
// ---------------------------------------------------------------------------

static std::vector<TableLayout> parse_o_stream(const std::vector<uint8_t>& o_data) {
    static const uint8_t MAGIC1[4] = {0x21, 0x43, 0x34, 0x12};
    std::vector<TableLayout> layouts;
    std::vector<std::string> seen;

    for (size_t i = 0; i + 32 <= o_data.size(); ++i) {
        if (memcmp(o_data.data()+i, MAGIC1, 4) != 0) continue;

        int32_t x, y;
        memcpy(&x, o_data.data()+i+8,  4);
        memcpy(&y, o_data.data()+i+12, 4);

        // Read null-terminated UTF-16-LE name at +28
        std::string name;
        size_t j = i + 28;
        while (j + 1 < o_data.size()) {
            uint16_t ch;
            memcpy(&ch, o_data.data()+j, 2);
            if (ch == 0) break;
            if (ch < 0x80)       name += char(ch);
            else if (ch < 0x800) { name += char(0xC0|(ch>>6)); name += char(0x80|(ch&0x3F)); }
            else                 { name += char(0xE0|(ch>>12)); name += char(0x80|((ch>>6)&0x3F)); name += char(0x80|(ch&0x3F)); }
            j += 2;
        }

        if (name.size() < 3 || name.size() > 60) continue;
        bool alnum = true;
        for (char c : name) if (!isalnum(c) && c!='_') { alnum=false; break; }
        if (!alnum) continue;

        // Keep only the first occurrence of each name
        if (std::find(seen.begin(), seen.end(), name) != seen.end()) continue;
        seen.push_back(name);
        layouts.push_back({name, x, y});
    }
    return layouts;
}

// ---------------------------------------------------------------------------
// Column resolution. The diagram names only the tables. Most relations use a column that both
// tables have; the others were matched by name and by counting which values are found in the
// parent (1.10.64).
// ---------------------------------------------------------------------------

static void resolve_fk_columns(DbManager& db, FkRelationship& fk) {
    struct Known { const char *child, *parent, *column, *parent_column; };
    static const Known known[] = {
        {"BaseCombatAIComponent", "AICombatRoles", "combatRole", "id"},
        {"SpeedchatMenu", "Emotes", "emoteId", "id"},
        {"Blueprints", "map_BlueprintCategory", "categoryid", "id"},
        {"BehaviorEffect", "MotionFX", "motionID", "id"},
        {"ItemComponent", "AccessoryDefaultLoc", "offsetGroupID", "GroupID"},
        {"BrickIDTable", "Objects", "NDObjectID", "id"},
        {"CurrencyDenominations", "Objects", "objectid", "id"},
        {"ObjectSkills", "Objects", "objectTemplate", "id"},
    };
    const auto parent_cols = db.column_names(fk.parent), child_cols = db.column_names(fk.child);
    auto find = [](const std::vector<std::string>& cols, const std::string& name) {
        for (const auto& c : cols)
            if (QString::fromStdString(c).compare(QString::fromStdString(name), Qt::CaseInsensitive) == 0) return c;
        return std::string();
    };
    for (const Known& k : known) {
        if (fk.child != k.child || fk.parent != k.parent) continue;
        fk.column = find(child_cols, k.column);
        fk.parent_column = find(parent_cols, k.parent_column);
        return;
    }
    for (const auto& pc : parent_cols) {
        const std::string cc = find(child_cols, pc);
        if (cc.empty()) continue;
        fk.column = cc;
        fk.parent_column = pc;
        return;
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

DiagramData decode_sysdiagrams(DbManager& db) {
    DiagramData result;
    if (!db.is_open()) { result.error = "No database open"; return result; }

    // Check table exists
    bool has_sysdiagrams = false;
    db.query("SELECT name FROM sqlite_master WHERE type='table' AND name='sysdiagrams';",
             [&](sqlite3_stmt*) { has_sysdiagrams = true; });
    if (!has_sysdiagrams) { result.error = "sysdiagrams table not found"; return result; }

    // Fetch the definition blob (base64 text stored in TEXT4 column)
    std::string b64;
    db.query("SELECT definition FROM sysdiagrams LIMIT 1;", [&](sqlite3_stmt* s) {
        const unsigned char* v = sqlite3_column_text(s, 0);
        if (v) b64 = reinterpret_cast<const char*>(v);
    });
    if (b64.empty()) { result.error = "sysdiagrams definition is empty"; return result; }

    auto raw = base64_decode(b64);
    if (raw.size() < 512) { result.error = "Decoded blob too small to be OLE2"; return result; }

    ole2::Cfb cfb;
    if (!ole2::parse(cfb, raw)) { result.error = "OLE2 parse failed"; return result; }

    auto f_data = ole2::get_stream(cfb, "f");
    auto o_data = ole2::get_stream(cfb, "o");

    if (f_data.empty()) { result.error = "OLE2 'f' stream not found"; return result; }

    result.fks     = parse_f_stream(f_data);
    result.layouts = parse_o_stream(o_data);

    // Resolve FK column names against live schema
    for (auto& fk : result.fks)
        resolve_fk_columns(db, fk);

    return result;
}

std::string fk_patch_sql(const FkRelationship& fk, DbManager& db) {
    if (fk.column.empty() || fk.parent_column.empty()) return "";
    const auto q = [](const std::string& name) { return DbManager::quoted(name); };

    bool exists = false;
    db.query("PRAGMA foreign_key_list(" + q(fk.child) + ");", [&](sqlite3_stmt* s) {
        exists |= fk.parent == reinterpret_cast<const char*>(sqlite3_column_text(s, 2)) &&
                  fk.column == reinterpret_cast<const char*>(sqlite3_column_text(s, 3));
    });
    if (exists) return "";

    // The table as it is now, with the relation added at the end, so relations added
    // earlier stay.
    std::string create;
    std::vector<std::string> others;  // its indexes and triggers
    db.query("SELECT type, sql FROM sqlite_master WHERE tbl_name = ? AND sql IS NOT NULL;", [&](sqlite3_stmt* s) {
        const std::string text = reinterpret_cast<const char*>(sqlite3_column_text(s, 1));
        if (std::string(reinterpret_cast<const char*>(sqlite3_column_text(s, 0))) == "table") create = text;
        else others.push_back(text);
    }, {QString::fromStdString(fk.child)});
    const size_t open = create.find('('), close = create.rfind(')');
    if (open == std::string::npos || close == std::string::npos) return "";

    const std::string temp = "_new_" + fk.child;
    std::string columns;
    bool rowid_column = false;
    db.query("PRAGMA table_info(" + q(fk.child) + ");", [&](sqlite3_stmt* s) {
        columns += ", " + q(reinterpret_cast<const char*>(sqlite3_column_text(s, 1)));
        rowid_column |= sqlite3_column_int(s, 5) > 0;
    });
    columns = rowid_column ? columns.substr(2) : "rowid" + columns;  // keep the row numbers

    std::ostringstream sql;
    sql << "-- " << fk.child << "." << fk.column << " -> " << fk.parent << "." << fk.parent_column << "\n"
        // SQLite wants the parent's column to be unique.
        << "CREATE UNIQUE INDEX IF NOT EXISTS " << q("unique_" + fk.parent + "_" + fk.parent_column)
        << " ON " << q(fk.parent) << "(" << q(fk.parent_column) << ");\n"
        << "CREATE TABLE " << q(temp) << " " << create.substr(open, close - open)
        << ",\n    FOREIGN KEY (" << q(fk.column) << ") REFERENCES " << q(fk.parent)
        << "(" << q(fk.parent_column) << ")" << create.substr(close) << ";\n"
        << "INSERT INTO " << q(temp) << " (" << columns << ") SELECT " << columns << " FROM " << q(fk.child) << ";\n"
        << "DROP TABLE " << q(fk.child) << ";\n"
        << "ALTER TABLE " << q(temp) << " RENAME TO " << q(fk.child) << ";\n";
    for (const std::string& other : others) sql << other << ";\n";
    return sql.str();
}

int register_fk_patches(DbManager& db, SchemaPatcher& patcher) {
    const DiagramData data = decode_sysdiagrams(db);
    int registered = 0;
    for (const auto& fk : data.fks) {
        const std::string sql = fk_patch_sql(fk, db);
        if (sql.empty()) continue;
        patcher.register_patch(fk.fk_name, "From the database diagram: " + fk.child + "." + fk.column + " -> " +
                                               fk.parent + "." + fk.parent_column, sql);
        ++registered;
    }
    return registered;
}

} // namespace cdclient_manager
