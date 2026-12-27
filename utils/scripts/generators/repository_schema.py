#!/usr/bin/env python3
"""Read current physical tables for repository-generator.pl, without starting World.

Run from the source root. --audit reports gaps without writing headers.
The account needs only schema metadata access on a disposable conversion.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "utils/db"))
import hs_layout
import hs_names


def choose_key(index_rows):
    """Prefer PRIMARY, then the narrowest complete unique key with mandatory columns."""
    choices = {}
    for name, column, nullable, prefix in index_rows:
        choices.setdefault(name, []).append((column, nullable, prefix))
    candidates = [(name != "PRIMARY", len(cols), name, [c for c, _, _ in cols])
                  for name, cols in choices.items()
                  if all(c and nullable == "NO" and prefix is None for c, nullable, prefix in cols)]
    return min(candidates)[-1] if candidates else []


def inspect_schema(cursor, db):
    cursor.execute("""
        SELECT c.TABLE_NAME, c.COLUMN_NAME, c.DATA_TYPE, c.COLUMN_TYPE, c.ORDINAL_POSITION,
               c.COLUMN_KEY, c.COLUMN_DEFAULT, c.EXTRA
        FROM information_schema.COLUMNS c JOIN information_schema.TABLES t
          ON c.TABLE_SCHEMA=t.TABLE_SCHEMA AND c.TABLE_NAME=t.TABLE_NAME
        WHERE c.TABLE_SCHEMA=%s AND t.TABLE_TYPE='BASE TABLE'
        ORDER BY c.TABLE_NAME, c.ORDINAL_POSITION
    """, (db,))
    rows = {}
    for table, col, *fields in cursor.fetchall():
        rows.setdefault(table, []).append([col, table, *fields])
    cursor.execute("""
        SELECT s.TABLE_NAME, s.INDEX_NAME, s.COLUMN_NAME, c.IS_NULLABLE, s.SUB_PART
        FROM information_schema.STATISTICS s LEFT JOIN information_schema.COLUMNS c
          ON c.TABLE_SCHEMA=s.TABLE_SCHEMA AND c.TABLE_NAME=s.TABLE_NAME AND c.COLUMN_NAME=s.COLUMN_NAME
        WHERE s.TABLE_SCHEMA=%s AND s.NON_UNIQUE=0
        ORDER BY s.TABLE_NAME, s.INDEX_NAME, s.SEQ_IN_INDEX
    """, (db,))
    keys = {}
    for table, *details in cursor.fetchall():
        keys.setdefault(table, []).append(details)
    return {name: {"columns": cols, "key": choose_key(keys.get(name, []))}
            for name, cols in rows.items()}


def inspect_runtime(runtime):
    import pymysql
    cfg, hs = hs_layout.read_runtime(runtime)
    player = cfg["server"]["database"]
    content = cfg["server"]["content_database"]
    settings = hs["database"]
    sources = {"character": player, "content": content,
               "runtime": dict(player, db=settings["runtime_schema"]),
               "logs": dict(player, db=settings["logs_schema"])}
    names = {c["db"].lower() for c in sources.values()}
    if len(names) != 4 or "" in names:
        raise ValueError("Expected the converted four-schema configuration")
    inventory = {}
    for role, conn in sources.items():
        with pymysql.connect(host=conn["host"], user=conn["username"], password=conn["password"],
                             port=int(conn["port"]), database=conn["db"], charset="utf8mb4",
                             autocommit=True, connect_timeout=10) as db, db.cursor() as cursor:
            cursor.execute("SET SESSION TRANSACTION READ ONLY")
            inventory[role] = inspect_schema(cursor, conn["db"])
            if not inventory[role]:
                raise ValueError(f"No base tables visible for {role}")
    return inventory


def repository_headers():
    base = ROOT / "common/repositories/base"
    return {p.name[len("base_"):-len("_repository.h")]: p.read_text(encoding="utf-8")
            for p in base.glob("base_*_repository.h")}


def declared_key(header):
    """Keep a fork-specific index change from silently changing row identity on regeneration."""
    combined = re.search(r"KeyFilter\(const [^\n]*\)\s*\{([^;]+);", header)
    if combined:
        return re.findall(r"`([A-Za-z_0-9]+)`\s*=", combined[1])
    single = re.search(r'PrimaryKey\(\)\s*\{\s*return std::string\("`?([A-Za-z_0-9]+)`?"\)', header)
    return [single[1]] if single else []


def plan(inventory, headers, requested):
    mapping = hs_names.registry()
    logical = {target: source for source, target in mapping.items()}.get(requested, requested)
    if not re.fullmatch("[a-z_][a-z0-9_]*", logical):
        raise ValueError("Invalid table name")
    names = sorted(headers) if logical == "all" else [logical]
    layout = hs_layout.classify(names)
    tasks, gaps = {}, {}
    for source, role in layout.items():
        physical = mapping.get(source, source)
        table = inventory[role].get(physical)
        if not table:
            gaps[source] = f"{role}.{physical} absent or not visible"
            continue
        columns = table["columns"]
        by_name = {r[0].lower(): r for r in columns}
        if not table["key"]:
            gaps[source] = "no complete non-null primary or unique key"
            continue
        if any(by_name[key.lower()][2] not in {"tinyint", "smallint", "mediumint", "int", "bigint",
                                             "char", "varchar", "enum"} for key in table["key"]):
            gaps[source] = "requires a reviewed key conversion"
            continue
        if any(not re.fullmatch("[A-Za-z_][A-Za-z0-9_]*", r[0]) or
               re.search("GENERATED|INVISIBLE", r[-1], re.I) for r in columns):
            gaps[source] = "requires a reviewed column projection"
            continue
        if source in headers:
            # A new fork-specific column would otherwise silently change serialization,
            # INSERT and REPLACE. Require an explicit schema review before expanding.
            body = headers[source]
            names_block = re.search(r"\bColumns\(\)\s*\{\s*return\s*\{(.*?)\};", body, re.S)
            if not names_block:
                raise ValueError(f"Unknown repository layout for {source}")
            declared = re.findall(r'"`?([a-zA-Z0-9_]+)`?"', names_block[1])
            if {c.lower() for c in declared} != set(by_name):
                gaps[source] = "projected columns differ from the table"
                continue
            if [c.lower() for c in declared_key(body)] != [c.lower() for c in table["key"]]:
                gaps[source] = "repository key differs from the table"
                continue
            columns = [by_name[name.lower()] for name in declared]
        tasks[source] = dict(table, columns=columns, physical=physical, role=role)
    return tasks, gaps


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("runtime", type=Path)
    p.add_argument("table", nargs="?", default="all")
    p.add_argument("--audit", action="store_true")
    args = p.parse_args()
    import pymysql
    try:
        inventory = inspect_runtime(args.runtime)
        headers = repository_headers()
        tasks, gaps = plan(inventory, headers, args.table)
        if args.audit:
            known = hs_names.registry()
            implemented = {known.get(t, t) for t in headers}
            missing = sorted(f"{r}.{t}" for r, tables in inventory.items() for t in tables if t not in implemented)
            print(json.dumps({"ready": len(tasks), "review": gaps, "without_generated_header": missing}, indent=2))
            return
        for name, why in gaps.items():
            print(f"Skipping {name}: {why}", file=sys.stderr)
        if not tasks:
            sys.exit("No repositories can be generated for this request")
        print(json.dumps(tasks))
    except pymysql.MySQLError as exc:
        sys.exit(f"Unable to inspect configured database ({exc.args[0]})")
    except (OSError, KeyError, ValueError) as exc:
        sys.exit(f"Repository generation stopped: {exc}")


if __name__ == "__main__":
    main()
