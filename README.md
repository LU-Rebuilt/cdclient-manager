# cdclient-manager

> **Work in progress**

Qt6-based CDClient database manager for LEGO Universe.

## Features

- **Table Editor** — Browse and edit any CDClient table with full undo/redo; right-click a cell to set it to NULL
- **Schema Patching** — Apply foreign key constraints and schema improvements from SQL scripts
- **Schema Diagrams** — Decode and view sysdiagrams from the database
- **Loot Editor** — Visual editors for loot tables, object loot, and vendor inventories
- **Skill Editor** — The behavior tree editor, built from the skill-editor repo
- **Patch Log** — View history of applied schema patches

## Building

Requires CMake 3.25+, C++20, and Qt6 (Widgets + Sql).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

Dependencies fetched automatically:
- [tool-common](https://github.com/LU-Rebuilt/tool-common) — shared Qt widgets
- [nlohmann/json](https://github.com/nlohmann/json) — JSON for behavior schema

## License

[GNU Affero General Public License v3.0](https://www.gnu.org/licenses/agpl-3.0.html) (AGPLv3)
