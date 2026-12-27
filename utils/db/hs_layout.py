#!/usr/bin/env python3
"""Plan, convert or verify a stopped monolithic EQEmu restore on one MariaDB server.

See docs/server/database-conversion.md. Run only against a disposable restore.
The input database becomes Character. Only convert changes database state.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import content_split
import hs_names
import hs_baseline
import hs_spawn
import hs_review
from hs_fork_schema import repair_extras, repository_gaps
from hs_legacy_schema import plan_legacy_schema, spell_bucket_key
from hs_layout_triggers import (
    attach_triggers, detach_triggers, load_triggers, review_template, trigger_receipt, validate_triggers,
)

ROOT = Path(__file__).resolve().parents[2]
ROLES = ("character", "content", "runtime", "logs")
CORE = {"db_version", "account", "character_data", "inventory", "items", "zone", "npc_types", "data_buckets"}
RESERVED = {"mysql", "sys", "information_schema", "performance_schema"}


def ident(s):
    return "`" + content_split.name(s) + "`"


def names(character, prefix):
    result = {r: content_split.name(character if r == "character" else f"{prefix}_{r}") for r in ROLES}
    normalized = {s.lower() for s in result.values()}
    if len(normalized) != 4 or normalized & RESERVED or not prefix:
        raise ValueError("Use four distinct, non-system schema names")
    return result


def inventories():
    cpp = (ROOT / "common/database/db_roles.cpp").read_text(encoding="utf-8")
    roles = {"content": content_split.inventory()}
    for key in ("logs", "runtime"):
        block = re.search(r"\bk" + key.title() + r"\s*=\s*\{([^{}]+)\};", cpp)
        if not block:
            raise ValueError(f"Review the C++ {key} table registry")
        rows = content_split.literals(block.group(1))
        if rows != sorted(set(rows)):
            raise ValueError(f"Unsorted or duplicate {key} table")
        roles[key] = hs_names.logical_names(rows)
    if "hs_audit_log" not in roles["logs"] or "runtime_data_buckets" not in roles["runtime"]:
        raise ValueError("Incomplete C++ role inventory")
    external = re.search(r"\bkExternalLogs\s*=\s*\{([^{}]+)\};", cpp)
    if not external:
        raise ValueError("Review the external log inventory")
    histories = content_split.literals(external[1])
    if histories != sorted(set(histories)) or roles["logs"].intersection(histories):
        raise ValueError("Unsorted or duplicate external history")
    roles["logs"].update(histories)
    mapped = {}
    for role, tables in roles.items():
        for t in tables:
            if t in mapped:
                raise ValueError(f"Multiple owners for {t}")
            mapped[t] = role
    return mapped


def classify(tables):
    mapping = inventories()
    layout = {}
    for table in sorted(tables):
        content_split.name(table)
        if table != table.lower() and table.lower() in mapping:
            raise ValueError(f"Review the case of table {table}")
        # Custom, unrecognized and value-bearing tables stay durable by default.
        layout[table] = mapping.get(table, "character")
    return layout


def version(key):
    header = (ROOT / "common/version.h").read_text(encoding="utf-8")
    match = re.search(r"^#define\s+" + key + r"\s+(\d+)\s*$", header, re.M)
    if not match:
        raise ValueError("Review common/version.h")
    return int(match.group(1))


def import_versions():
    return hs_baseline.import_version("SERVER"), hs_baseline.import_version("CUSTOM")


def target_versions():
    return version("CURRENT_BINARY_DATABASE_VERSION"), version("CUSTOM_BINARY_DATABASE_VERSION")


def rows(cur, sql, args=()):
    cur.execute(sql, args)
    return cur.fetchall()


def one(cur, sql, args=()):
    result = rows(cur, sql, args)
    if len(result) != 1:
        raise ValueError("Expected exactly one metadata record")
    return result[0]


def table_info(cur, db):
    return {t: engine for t, engine in rows(cur, """
        SELECT TABLE_NAME, ENGINE FROM information_schema.TABLES
        WHERE TABLE_SCHEMA=%s AND TABLE_TYPE='BASE TABLE' ORDER BY TABLE_NAME
    """, (db,))}


def columns(cur, db):
    result = {}
    for t, col, typ in rows(cur, """
        SELECT TABLE_NAME, COLUMN_NAME, COLUMN_TYPE FROM information_schema.COLUMNS
        WHERE TABLE_SCHEMA=%s ORDER BY TABLE_NAME, ORDINAL_POSITION
    """, (db,)):
        result.setdefault(t, {})[col] = typ
    return result


def event_index(cur, db, fields):
    """Cover the HS Control character timeline without duplicating a suitable index."""
    if not {"character_id", "created_at", "id"} <= fields.get("player_event_logs", {}).keys():
        return []
    indexes = {}
    for key, col, length in rows(cur, """
        SELECT INDEX_NAME, COLUMN_NAME, SUB_PART FROM information_schema.STATISTICS
        WHERE TABLE_SCHEMA=%s AND TABLE_NAME='player_event_logs' AND INDEX_TYPE='BTREE'
        ORDER BY INDEX_NAME, SEQ_IN_INDEX
    """, (db,)):
        indexes.setdefault(key, []).append(col if length is None else None)
    for cols in indexes.values():
        # InnoDB appends the primary key to a secondary index.
        if cols[:3] == ["character_id", "created_at", "id"] or (
                cols == ["character_id", "created_at"] and indexes.get("PRIMARY") == ["id"]):
            return []
    if "idx_hs_character_timeline" in indexes:
        raise ValueError("Conflicting idx_hs_character_timeline on player_event_logs")
    return ["CREATE INDEX idx_hs_character_timeline ON player_event_logs (character_id, created_at, id)"]


def snapshot_index(cur, db, fields):
    """Support per-character history without changing the time-first expiry key."""
    table = "inventory_snapshots"
    if table not in fields:
        return []
    # During plan these columns may still have their newer EQEmu spellings.
    normalized = {"character_id": "charid", "slot_id": "slotid"}
    key = ["charid", "time_index", "slotid"]
    if not set(key) <= {normalized.get(c, c) for c in fields[table]}:
        return []
    indexes = {}
    for name, col in rows(cur, """
        SELECT INDEX_NAME, COLUMN_NAME FROM information_schema.STATISTICS
        WHERE TABLE_SCHEMA=%s AND TABLE_NAME=%s AND INDEX_TYPE='BTREE' ORDER BY INDEX_NAME, SEQ_IN_INDEX
    """, (db, table)):
        indexes.setdefault(name, []).append(normalized.get(col, col))
    primary = indexes.get("PRIMARY", [])
    for cols in indexes.values():
        effective = cols + [c for c in primary if c not in cols]
        if effective[:3] == key:
            return []
    if "idx_hs_snapshot_history" in indexes:
        raise ValueError("Conflicting idx_hs_snapshot_history on inventory_snapshots")
    return ["CREATE INDEX idx_hs_snapshot_history ON inventory_snapshots (charid, time_index, slotid)"]


def duplicate_spawn_index(cur, db, fields):
    """Only the known exact pair. Never infer duplicate indexes from their first columns."""
    if "spawn2" not in fields:
        return []
    # MariaDB 10.5 has no IGNORED column. An ignored index cannot replace an active one.
    ignored = "IGNORED" if rows(cur, """SELECT 1 FROM information_schema.COLUMNS
        WHERE TABLE_SCHEMA='information_schema' AND TABLE_NAME='STATISTICS' AND COLUMN_NAME='IGNORED'""") else "'NO'"
    keys = rows(cur, f"""SELECT INDEX_NAME, COLUMN_NAME, NON_UNIQUE, INDEX_TYPE, SUB_PART,
        COLLATION, INDEX_COMMENT, {ignored} FROM information_schema.STATISTICS
        WHERE TABLE_SCHEMA=%s AND TABLE_NAME='spawn2'
        AND INDEX_NAME IN ('spawngroupID','spawn2_spawngroupid_idx')""", (db,))
    expected = {(name, "spawngroupID", 1, "BTREE", None, "A", "", "NO")
                for name in ("spawngroupID", "spawn2_spawngroupid_idx")}
    if len(keys) != 2 or set(keys) != expected:
        return []
    if rows(cur, """SELECT 1 FROM information_schema.KEY_COLUMN_USAGE
        WHERE REFERENCED_TABLE_NAME IS NOT NULL AND
        ((TABLE_SCHEMA=%s AND TABLE_NAME='spawn2' AND COLUMN_NAME='spawngroupID')
        OR (REFERENCED_TABLE_SCHEMA=%s AND REFERENCED_TABLE_NAME='spawn2'
        AND REFERENCED_COLUMN_NAME='spawngroupID')) LIMIT 1""", (db, db)):
        return []
    return ["ALTER TABLE spawn2 DROP INDEX spawn2_spawngroupid_idx"]


def versions(cur, fields):
    cols = fields["db_version"]
    fields = [ident(k) if k in cols else "0" for k in ("version", "bots_version", "custom_version")]
    return tuple(map(int, one(cur, "SELECT " + ",".join(fields) + " FROM db_version")))


def check_history(cur, fields, custom):
    # World can backfill its ledger from a version number. That is unsafe when
    # importing another fork whose custom version may mean something different.
    if not custom:
        return
    if not {"version", "set", "state"} <= fields.get("hs_migrations_applied", {}).keys():
        raise ValueError("Nonzero custom_version without a Hailstone migration ledger")
    applied = {int(v) for v, in rows(cur, """
        SELECT version FROM hs_migrations_applied WHERE `set`='custom' AND state='applied'
    """)}
    if missing := set(range(1, custom + 1)) - applied:
        raise ValueError(f"Missing applied migrations: {sorted(missing)}")


def audit(cur, schemas):
    db = schemas["character"]
    tables = table_info(cur, db)
    if missing := CORE - tables.keys():
        raise ValueError(f"Missing base tables on the monolithic restore: {sorted(missing)}")
    layout = classify(tables)
    views = [v for v, in rows(cur, "SELECT TABLE_NAME FROM information_schema.VIEWS WHERE TABLE_SCHEMA=%s", (db,))]
    changes = hs_names.renames(layout, views)
    moved = {t: schemas[r] for t, r in layout.items() if r != "character" or t in changes}
    triggers = load_triggers(cur, db, moved, changes)
    fields = columns(cur, db)
    current = versions(cur, fields)
    target, custom = import_versions()
    repairs = plan_legacy_schema(fields, current[0], spell_bucket_key(cur, db))
    repairs += repair_extras(fields, current[0])
    checked, gaps = repository_gaps(fields)
    problems = []
    if current[0] < 9000 or "schema_family" in fields["db_version"]:
        problems.append("Expected an unconverted EQEmu 9xxx restore")
    if "hs_deploys" in tables and "active" in fields["hs_deploys"] and rows(cur, "SELECT 1 FROM hs_deploys WHERE active=1 LIMIT 1"):
        problems.append("Resolve active deployments before converting")
    trader = fields.get("trader", {})
    if ("item_unique_id" in trader and "item_sn" not in trader
            and rows(cur, "SELECT 1 FROM trader LIMIT 1")):
        problems.append("Legacy trader listings lack numeric inventory serials. Reconcile in the old server first.")
    if current[2] > custom:
        problems.append("Unknown custom migration track newer than this checkout")
    else:
        try:
            check_history(cur, fields, current[2])
        except ValueError as e:
            problems.append(str(e))
    for t, engine in tables.items():
        if engine not in ("InnoDB", "MyISAM"):
            problems.append(f"Unsupported table engine for {t}: {engine}")
    present = {s.lower() for s, in rows(cur, "SELECT SCHEMA_NAME FROM information_schema.SCHEMATA")}
    for key in ROLES[1:]:
        if schemas[key].lower() in present:
            problems.append(f"Destination already exists: {schemas[key]}")
    # Cross-role FKs can change DDL and backup ordering. Refuse instead of
    # disabling FK checks or silently losing constraints in CREATE TABLE LIKE.
    for src, table, dest, parent in foreign_keys(cur, [db]):
        if src != db or dest != db or layout.get(table) != layout.get(parent):
            problems.append(f"Review cross-schema foreign key {table} -> {parent}")
    if one(cur, "SELECT COUNT(*) FROM information_schema.EVENTS WHERE EVENT_SCHEMA=%s", (db,))[0]:
        problems.append("Remove scheduled events from this isolated restore before converting")
    return {
        "schemas": schemas, "versions": current, "import_server": target, "import_custom": custom,
        "target_server": target_versions()[0], "target_custom": target_versions()[1],
        "clear_history": sorted(hs_names.HISTORY),
        "export_reward_maps": sorted(hs_baseline.ID_MAPS.keys() & tables.keys()),
        "layout": layout, "myisam": sorted(t for t in tables if tables[t] == "MyISAM"),
        "repairs": repairs, "blockers": problems, "renames": changes,
        "repositories_checked": checked, "missing_columns_before_upgrade": gaps,
        "triggers_requiring_review": len(triggers),
        "indexes": event_index(cur, db, fields) + snapshot_index(cur, db, fields)
                   + duplicate_spawn_index(cur, db, fields),
    }, triggers


def foreign_keys(cur, schemas):
    return rows(cur, """
        SELECT TABLE_SCHEMA, TABLE_NAME, REFERENCED_TABLE_SCHEMA, REFERENCED_TABLE_NAME
        FROM information_schema.KEY_COLUMN_USAGE WHERE REFERENCED_TABLE_NAME IS NOT NULL
        AND (TABLE_SCHEMA IN %s OR REFERENCED_TABLE_SCHEMA IN %s)
    """, (tuple(schemas), tuple(schemas)))


def fingerprint(cur, db, table):
    # Native checksum scans stored bytes. Counts also make mismatches easy
    # to diagnose without recording any game data in the operator manifest.
    path = f"{ident(db)}.{ident(table)}"
    count = one(cur, f"SELECT COUNT(*) FROM {path}")[0]
    checksum = one(cur, f"CHECKSUM TABLE {path} EXTENDED")[1]
    if checksum is None:
        raise ValueError(f"Checksum unavailable for {table}")
    return [count, int(checksum)]


def ready(cur, db):
    fields = columns(cur, db)
    server, bots, custom = versions(cur, fields)
    if "bot_data" in fields and bots < hs_baseline.import_version("BOTS"):
        raise ValueError("Restored bot data requires a matching bot database upgrade")
    required_server, required_custom = import_versions()
    if server < required_server or custom != required_custom:
        raise ValueError("A matching Hailstone world database:updates run is required")
    check_history(cur, fields, custom)
    if rows(cur, """SELECT 1 FROM data_buckets
                    WHERE character_id=0 AND COALESCE(account_id,0)=0 AND (npc_id>0 OR bot_id=0) LIMIT 1"""):
        raise ValueError("World left legacy runtime buckets in data_buckets")
    if plan_legacy_schema(fields, server, spell_bucket_key(cur, db)) or repair_extras(fields, server):
        raise ValueError("Legacy repairs still pending")
    _, gaps = repository_gaps(fields)
    if gaps:
        raise ValueError(f"Repository columns missing after migrations: {gaps}")
    if not {"hs_quest", "hs_content_meta", "runtime_data_buckets", "hs_audit_log"} <= table_info(cur, db).keys():
        raise ValueError("Engine tables missing after migration")


def write_private(path, data):
    # Config and trigger artifacts can contain secrets. Never overwrite old evidence.
    with open(path, "x", encoding="utf-8", opener=lambda p, flags: os.open(p, flags, 0o600)) as f:
        json.dump(data, f, indent=2, sort_keys=True)
        f.write("\n")


def config_for(cfg, hs, schemas):
    # Copy via JSON so the unsplit runtime given to world remains unchanged.
    cfg, hs = json.loads(json.dumps([cfg, hs]))
    server = cfg["server"]
    server["content_database"] = dict(server["database"], db=schemas["content"])
    # QueryServ still uses unqualified names, including Character tables.
    server["qsdatabase"] = dict(server["database"])
    server["auto_database_updates"] = False
    hs.setdefault("database", {}).update(runtime_schema=schemas["runtime"],
                                         logs_schema=schemas["logs"], compact_names=True, migrate_at_boot=False)
    if "spire" in cfg:
        cfg["spire"].update(launcher_start=False, disable_auto_updates=True)
    if "web-admin" in cfg:
        cfg["web-admin"].setdefault("launcher", {}).update(isRunning=False, minZoneProcesses=0)
    return cfg, hs


def view_receipt(cur, schemas, layout, changes):
    """Detect changed targets, predicates or projections even on empty base tables."""
    definitions = {(db, name): (security, writable, algorithm, sql)
                   for db, name, security, writable, algorithm, sql in rows(cur, """
        SELECT TABLE_SCHEMA, TABLE_NAME, SECURITY_TYPE, IS_UPDATABLE, ALGORITHM, VIEW_DEFINITION
        FROM information_schema.VIEWS WHERE TABLE_SCHEMA IN %s
    """, (tuple(schemas.values()),))}
    receipt = {}
    for role, table, _, _ in hs_names.aliases(layout, changes):
        db = schemas[role]
        view = definitions.get((db, table))
        if not view or view[:3] != ("INVOKER", "YES", "MERGE") or not view[3]:
            raise ValueError(f"Missing or non-updatable invoker view for {role}.{table}")
        cur.execute(f"SELECT * FROM {ident(db)}.{ident(table)} LIMIT 0")
        key = table if role == "character" else f"{role}.{table}"
        receipt[key] = hashlib.sha256(view[3].encode("utf-8")).hexdigest()
    return receipt


def read_manifest(cur, schemas, layout, changes):
    return {
        "format": 2,
        "schemas": schemas,
        "layout": layout,
        "renames": changes,
        "data": {t: fingerprint(cur, schemas["character"], t) for t in layout},
        "foreign_keys": sorted([
            [schemas[layout[t]], changes.get(t, t), schemas[layout[p]], changes.get(p, p)]
            for _, t, _, p in foreign_keys(cur, [schemas["character"]])
        ]),
    }


def verify(cur, manifest):
    schemas, layout = manifest["schemas"], manifest["layout"]
    if manifest["format"] not in (1, 2, 3) or set(schemas) != set(ROLES) or not CORE <= layout.keys():
        raise ValueError("Not a complete conversion manifest")
    changes = manifest["renames"] if manifest["format"] >= 2 else {}
    if manifest["format"] == 3:
        hs_baseline.verify(cur, layout)
    if manifest["format"] == 3 and changes != hs_names.renames(layout):
        raise ValueError("Unexpected physical names in the conversion manifest")
    for role in ROLES:
        actual = table_info(cur, schemas[role])
        expected = {changes.get(t, t) for t, owner in layout.items() if owner == role}
        if diff := sorted(actual.keys() ^ expected):
            raise ValueError(f"{role}: missing or unexpected base tables {diff}")
        if any(engine != "InnoDB" for engine in actual.values()):
            raise ValueError(f"{role}: non-InnoDB table")
    fks = sorted(list(row) for row in foreign_keys(cur, list(schemas.values())))
    if fks != manifest["foreign_keys"]:
        raise ValueError("Foreign key endpoints changed")
    if trigger_receipt(cur, list(schemas.values())) != manifest["trigger_receipt"]:
        raise ValueError("Trigger definitions or order changed")
    if view_receipt(cur, schemas, layout, changes) != manifest["view_receipt"]:
        raise ValueError("Compatibility view definition changed")
    for t, role in layout.items():
        if fingerprint(cur, schemas[role], changes.get(t, t)) != manifest["data"][t]:
            raise ValueError(f"Count or checksum mismatch in {role}.{t}")


def split(cur, plan, output, review):
    schemas = plan["schemas"]
    db = schemas["character"]
    layout = plan["layout"]
    changes = hs_names.renames(layout)
    if changes != plan.get("renames", changes):
        raise ValueError("Physical names changed after preflight")
    moved = {t: schemas[r] for t, r in layout.items() if r != "character" or t in changes}
    triggers = load_triggers(cur, db, moved, changes)
    validate_triggers(triggers, review)
    charset, collation = one(cur, """
        SELECT DEFAULT_CHARACTER_SET_NAME, DEFAULT_COLLATION_NAME
        FROM information_schema.SCHEMATA WHERE SCHEMA_NAME=%s
    """, (db,))
    manifest = read_manifest(cur, schemas, layout, changes)
    if plan.get("baseline") == 1:
        manifest["format"] = 3
    write_private(output / "before-split.json", manifest)
    for role in ROLES[1:]:
        cur.execute(f"CREATE DATABASE {ident(schemas[role])} CHARACTER SET "
                    f"{content_split.name(charset)} COLLATE {content_split.name(collation)}")
    # Don't COPY or rebuild the whole database. One metadata move preserves
    # keys, indexes, text encodings and AUTO_INCREMENT values. DDL is not
    # transactional on all supported MariaDB versions. Only run on a restore.
    detach_triggers(cur, triggers)
    cur.execute("RENAME TABLE " + ", ".join(
        f"{ident(db)}.{ident(t)} TO {ident(dest)}.{ident(changes.get(t, t))}" for t, dest in moved.items()))
    for role, table, owner, physical in hs_names.aliases(layout, changes):
        cur.execute(f"CREATE ALGORITHM=MERGE SQL SECURITY INVOKER VIEW {ident(schemas[role])}.{ident(table)} "
                    f"AS SELECT * FROM {ident(schemas[owner])}.{ident(physical)}")
    attach_triggers(cur, triggers, review)
    manifest["view_receipt"] = view_receipt(cur, schemas, layout, changes)
    manifest["trigger_receipt"] = trigger_receipt(cur, list(schemas.values()))
    write_private(output / "manifest.json", manifest)
    verify(cur, manifest)
    return manifest


def read_runtime(runtime):
    cfg = json.loads((runtime / "eqemu_config.json").read_text(encoding="utf-8"))
    path = runtime / "hailstorm.json"
    hs = json.loads(path.read_text(encoding="utf-8")) if path.exists() else {}
    return cfg, hs


def check_unsplit(cfg, hs):
    server = cfg["server"]
    if (server.get("content_database", {}).get("host") or
            any(d.get(k) for d in (server["database"], hs.get("database", {}))
                for k in ("runtime_schema", "logs_schema", "compact_names"))):
        raise ValueError("This operation expects one unsplit database")

    qs = server.get("qsdatabase", {})
    if qs.get("host") and any(str(qs.get(k, "")) != str(server["database"].get(k, ""))
                              for k in ("host", "port", "db")):
        raise ValueError("A separate QueryServ database requires its own import before conversion")


def check_idle(cur, db):
    if one(cur, """
        SELECT COUNT(*) FROM information_schema.PROCESSLIST
        WHERE DB=%s AND ID<>CONNECTION_ID()
    """, (db,))[0]:
        raise ValueError("Close other connections to the restored database before converting")


def native(world, output, database, command, *options, schemas=None):
    # Never let the executable follow the original runtime's service addresses,
    # paths, or legacy config conversions. Give it only the checked connection.
    server = {"database": database, "auto_database_updates": False}
    cfg, hs = {"server": server}, {}
    if schemas:
        cfg, hs = config_for(cfg, hs, schemas)
    with tempfile.TemporaryDirectory(dir=output) as folder:
        cwd = Path(folder)
        write_private(cwd / "eqemu_config.json", cfg)
        write_private(cwd / "hailstorm.json", hs)
        probe = command == "database:version"
        result = subprocess.run([str(world), command, *options], cwd=cwd, check=True,
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE if probe else None,
                                text=True, timeout=60 if probe else None)
        if probe:
            v = json.loads(result.stdout)
            if (v["database_version"], v["custom_database_version"]) != target_versions():
                raise ValueError("World database versions differ from this checkout")
            return v["bots_database_version"]


def protected_counts(cur, layout):
    # The full checksum baseline follows the native migrations. Also protect the
    # counts of existing value-bearing rows while upgrading the legacy schema.
    protected = {
        "account", "character_data", "character_currency", "inventory", "inventory_snapshots",
        "sharedbank", "guild_bank", "character_corpses", "character_corpse_items", "object_contents",
        "character_parcels", "character_parcels_containers", "trader", "buyer", "bot_inventories",
        "character_buffs", "character_pet_buffs", "merc_buffs", "spell_buckets",
    }
    counts = {t: one(cur, f"SELECT COUNT(*) FROM {ident(t)}")[0] for t in sorted(protected & layout.keys())}
    counts["combined_buckets"] = sum(
        one(cur, f"SELECT COUNT(*) FROM {ident(t)}")[0]
        for t in ("data_buckets", "runtime_data_buckets") if t in layout
    )
    return counts


def upgrade(cur, plan, args, database):
    db = plan["schemas"]["character"]
    expected_bots = 0
    if args.world:
        expected_bots = native(args.world, args.out, database, "database:version")
        if ("bot_data" in plan["layout"] and not expected_bots
                and plan["versions"][1] < hs_baseline.import_version("BOTS")):
            raise ValueError("Enable bot migrations on the restored default ruleset before importing bot data")
    else:
        # An already upgraded restore may be split without a local World binary.
        ready(cur, db)
    for table in plan["myisam"]:
        count = one(cur, f"SELECT COUNT(*) FROM {ident(table)}")
        cur.execute(f"ALTER TABLE {ident(table)} ENGINE=InnoDB")
        if count != one(cur, f"SELECT COUNT(*) FROM {ident(table)}"):
            raise ValueError(f"Engine conversion changed the row count of {table}")
    for sql in plan["repairs"]:
        cur.execute(sql)
    if args.world:
        native(args.world, args.out, database, "database:updates", "--phase", "all", "--skip-backup",
               "--import-legacy", db)
    ready(cur, db)
    if expected_bots and versions(cur, columns(cur, db))[1] < hs_baseline.import_version("BOTS"):
        raise ValueError("World did not finish the bot database migrations")


def convert(cur, schemas, args, cfg, hs):
    db = schemas["character"]
    if args.offline_copy != db:
        raise ValueError("--offline-copy must match the restored database name exactly")
    if args.world and not args.world.is_file():
        raise ValueError("World binary does not exist")
    review = json.loads(args.review.read_text(encoding="utf-8")) if args.review else None
    if one(cur, "SELECT GET_LOCK(%s,0)", ("hs-layout:" + db,))[0] != 1:
        raise ValueError("Another conversion is running")
    # The connection owns the advisory lock until close.
    check_idle(cur, db)
    plan, triggers = audit(cur, schemas)
    if plan["blockers"]:
        raise ValueError("; ".join(plan["blockers"]))
    validate_triggers(triggers, review)
    if args.world:
        database = cfg["server"]["database"]
        if database["host"].lower() == "localhost":
            raise ValueError("Use an explicit TCP address for both PyMySQL and World, not localhost/socket")
        if not database["host"] or not 0 < int(database["port"]) < 65536:
            raise ValueError("Invalid World database address or port")
    if not args.world and plan["repairs"]:
        raise ValueError("Supply the matching --world binary to upgrade a legacy restore")
    args.out.mkdir(mode=0o700, parents=False, exist_ok=False)
    plan["protected_counts"] = protected_counts(cur, plan["layout"])
    write_private(args.out / "before.json", plan)
    cur.execute("SET SESSION lock_wait_timeout=10, innodb_lock_wait_timeout=10")
    cur.execute("SET SESSION sql_mode=CONCAT_WS(',', NULLIF(@@sql_mode,''), 'STRICT_ALL_TABLES')")
    upgrade(cur, plan, args, cfg["server"]["database"])
    # Discover the new tables added by the native migration runner. Do not
    # assume its output matches the preflight inventory.
    check_idle(cur, db)
    hs_spawn.prepare(cur, db)
    after, _ = audit(cur, schemas)
    if missing := sorted(plan["layout"].keys() - after["layout"].keys()):
        raise ValueError(f"Source tables disappeared during migration: {missing}")
    counts = protected_counts(cur, after["layout"])
    if changed := sorted(t for t, n in plan["protected_counts"].items() if counts.get(t) != n):
        raise ValueError(f"Protected row counts changed during migration: {changed}")
    if after["blockers"] or after["myisam"] or after["repairs"]:
        raise ValueError(f"Post-migration preflight failed: {after['blockers']}, "
                         f"non-InnoDB {after['myisam']}, remaining repairs {len(after['repairs'])}")
    for sql in after["indexes"]:
        cur.execute(sql)
    # All previous upgrade tracks were verified on the copy. Only the four
    # named control tables lose their history. Never erase game, audit or backup data.
    write_private(args.out / "legacy-control.json", {
        t: fingerprint(cur, db, t) for t in sorted(hs_names.HISTORY | {"db_version"})
    })
    maps = after["export_reward_maps"]
    hs_baseline.install(cur, db, columns(cur, db), maps, args.out, write_private)
    for table in maps:
        del after["layout"][table]
    after["baseline"] = 1
    manifest = split(cur, after, args.out, review)
    if args.world:
        native(args.world, args.out, cfg["server"]["database"], "database:engine-ddl", schemas=schemas)
    new_cfg, new_hs = config_for(cfg, hs, schemas)
    write_private(args.out / "eqemu_config.json", new_cfg)
    write_private(args.out / "hailstorm.json", new_hs)
    print(f"Verified {len(manifest['layout'])} base tables. Review the staged configuration before startup.")


def verify_runtime(cfg, hs, manifest):
    schemas = manifest["schemas"]
    server = cfg["server"]
    if server["database"]["db"] != schemas["character"]:
        raise ValueError("Manifest belongs to another database")
    if manifest["format"] >= 2:
        opts = hs.get("database", {})
        content = server.get("content_database", {})
        if (opts.get("compact_names") is not True or content.get("db") != schemas["content"]
                or any(opts.get(r + "_schema") != schemas[r] for r in ("runtime", "logs"))
                or any(str(content.get(k)) != str(server["database"].get(k)) for k in ("host", "port"))):
            raise ValueError("Use the staged four-schema runtime and matching compact_names setting for verification")


def run(cur, args, cfg, hs):
    db = content_split.name(cfg["server"]["database"]["db"])
    if one(cur, "SELECT DATABASE()")[0] != db:
        raise ValueError("Unexpected database connection")
    if args.mode == "verify":
        manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
        verify_runtime(cfg, hs, manifest)
        verify(cur, manifest)
        print("Layout, checksums and foreign key endpoints match")
        return
    check_unsplit(cfg, hs)
    schemas = names(db, args.prefix)
    if args.mode == "plan":
        plan, triggers = audit(cur, schemas)
        print(json.dumps(plan, sort_keys=True, indent=2))
        if args.export_triggers:
            write_private(args.export_triggers, review_template(triggers))
        if args.table_report:
            hs_review.write_report(args.table_report, plan, *hs_review.metadata(cur, db))
        if plan["blockers"]:
            raise ValueError("Resolve the listed blockers before converting")
        return
    convert(cur, schemas, args, cfg, hs)


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="mode", required=True)
    for mode in ("plan", "convert", "verify"):
        cmd = sub.add_parser(mode)
        cmd.add_argument("--runtime", type=Path, required=True, help="directory containing eqemu_config.json")
        if mode != "verify":
            cmd.add_argument("--prefix", required=True, help="prefix for the three NEW schemas")
        if mode == "plan":
            cmd.add_argument("--export-triggers", type=Path)
            cmd.add_argument("--table-report", type=Path, help="new private TSV with table and index review")
        elif mode == "convert":
            cmd.add_argument("--offline-copy", required=True, help="exact name of the disposable restored database")
            cmd.add_argument("--out", required=True, type=Path, help="new private output directory")
            cmd.add_argument("--world", type=lambda s: Path(s).resolve(), help="Hailstone World binary for migrations")
            cmd.add_argument("--review", type=Path, help="operator-reviewed trigger definitions")
        else:
            cmd.add_argument("--manifest", type=Path, required=True)
    return p


def main():
    args = parser().parse_args()
    try:
        import pymysql
    except ImportError:
        sys.exit("Install the converter dependencies from utils/db/requirements.txt")
    try:
        cfg, hs = read_runtime(args.runtime)
        conn = cfg["server"]["database"]
        with pymysql.connect(host=conn["host"], user=conn["username"], password=conn["password"],
                             port=int(conn["port"]), database=conn["db"], charset="utf8mb4",
                             autocommit=True, connect_timeout=10) as connection:
            with connection.cursor() as cur:
                if args.mode != "convert":
                    cur.execute("SET SESSION TRANSACTION READ ONLY")
                run(cur, args, cfg, hs)
    except pymysql.MySQLError as e:
        # Never include statements, credentials, player data or trigger bodies.
        sys.exit(f"Database error {e.args[0]}. Stop and inspect the offline restore before retrying.")
    except (ValueError, OSError, KeyError, subprocess.SubprocessError) as e:
        sys.exit(f"Conversion stopped: {e}")


if __name__ == "__main__":
    main()
