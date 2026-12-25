#!/usr/bin/env python3
"""Checks src/core/columns.json against databases made from a cdclient.fdb.

  tests/check_columns.py cdclient.sqlite [another.sqlite ...]

Every table and column must have an entry, and no entry may be for something none of the databases
has. Every list of values must cover what occurs. Exits with 1 if not; exceptions are listed below.
"""
import json
import pathlib
import re
import sqlite3
import sys

FIELDS = {"about", "unit", "values", "refers", "used", "sure", "source"}
# Broken rows in LEGO's own data: values that mean nothing
EXCEPTIONS = {
    ("mapIcon", "iconState"): {"183"},  # one vendor of the later database; the number of its icon by mistake
}


def values_of(value):
    """The numbers of a cell: one, or several in a text."""
    if isinstance(value, float) and value.is_integer():
        value = int(value)
    if isinstance(value, str):
        return [part.strip() for part in re.split(r"[,;|]", value) if part.strip()]
    return [str(value)]


def main(paths):
    columns = json.loads((pathlib.Path(__file__).parent.parent / "src/core/columns.json").read_text(encoding="utf-8"))
    columns.pop("_about")
    errors, tables, seen = [], 0, set()
    for table, entry in columns.items():
        if not entry.get("about"):
            errors.append(f"{table}: says nothing")
        for name, column in entry["columns"].items():
            at = f"{table}.{name}"
            if not column.get("about") or not column.get("source") or set(column) - FIELDS:
                errors.append(f"{at}: about or source missing, or an unknown field")
            if column.get("used") not in ("client", "server", "both", "nothing") or column.get("sure") not in ("code", "data", "server", "guess"):
                errors.append(f"{at}: wrong used or sure")
            if refers := column.get("refers"):
                parent, key = refers.split(".")
                if key not in columns.get(parent, {"columns": {}})["columns"]:
                    errors.append(f"{at}: refers to {refers}, which is not there")
    for path in paths:
        db = sqlite3.connect(f"{pathlib.Path(path).resolve().as_uri()}?mode=ro", uri=True)
        db.text_factory = lambda b: b.decode("utf-8", "replace")
        for (table,) in db.execute("SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY name").fetchall():
            tables += 1
            known = columns.get(table, {"columns": {}})["columns"]
            if table not in columns:
                errors.append(f"{table}: no entry")
            for row in db.execute(f'PRAGMA table_info("{table}")').fetchall():
                name = row[1]
                seen.add((table, name))
                if name not in known:
                    errors.append(f"{table}.{name}: no entry")
                    continue
                values = known[name].get("values")
                if not values:
                    continue
                for (value,) in db.execute(f'SELECT DISTINCT "{name}" FROM "{table}" WHERE "{name}" IS NOT NULL').fetchall():
                    for part in values_of(value):
                        if part not in values:
                            known_exception = part in EXCEPTIONS.get((table, name), ())
                            (print if known_exception else errors.append)(
                                f"{table}.{name}: value {part} has no meaning" + (" (known)" if known_exception else ""))
    for table, entry in columns.items():
        for name in entry["columns"]:
            if (table, name) not in seen:
                errors.append(f"{table}.{name}: not in any of the databases")
    for e in sorted(set(errors)):
        print(e)
    print(f"{len(paths)} databases, {tables} tables, {len(seen)} columns with an entry, {len(set(errors))} errors")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]) if len(sys.argv) > 1 else __doc__)
