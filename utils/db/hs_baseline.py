"""Seal the offline import after the last historical upgrade, before the physical move."""
from __future__ import annotations

import json
from pathlib import Path
import re

from hs_names import HISTORY, NON_CHARACTER, registry

ROOT = Path(__file__).resolve().parents[2]
CONTRACTS = {
    "hs_migrations_applied": {"set", "version", "phase", "state", "applied_at", "release", "gtid_after"},
    "hs_releases": {"sha", "manifest", "state", "added_at"},
    "hs_deploys": {"id", "from_sha", "to_sha", "state", "active", "started_at"},
    "hs_deploy_steps": {"deploy_id", "seq", "phase", "state", "started_at"},
}


# PR 5119 left two temporary ID translations beside the real achievements and
# earned rewards. Retain the translations in the private import evidence.
ID_MAPS = {
    "__pr5119_reward_id_map": ("reward_id", "source_type", "legacy_reward_id"),
    "__pr5119_reward_set_id_map": ("reward_set_id", "source_type", "legacy_reward_set_id"),
}


def export_maps(cur, fields, tables, path, write_private):
    data = {}
    for table in tables:
        cols = ID_MAPS[table]
        types = fields.get(table, {})
        if tuple(types) != cols or any(
                not re.fullmatch(kind + r"(?:\(\d+\))? unsigned", types[col])
                for col, kind in zip(cols, ("int", "tinyint", "bigint"))):
            raise ValueError(f"Review unrecognized reward migration table {table}")
        cur.execute(f"SHOW CREATE TABLE `{table}`")
        ddl = cur.fetchone()[1]
        cur.execute(f"SELECT {', '.join(cols)} FROM `{table}` ORDER BY {cols[0]}")
        data[table] = dict(ddl=ddl, columns=list(cols), rows=[list(row) for row in cur.fetchall()])
    if data:
        write_private(path, data)
        if json.loads(path.read_text(encoding="utf-8")) != data:
            raise ValueError("Cannot verify archived reward ID translations")


def import_version(track):
    header = (ROOT / "utils/db/legacy/versions.h").read_text(encoding="utf-8")
    match = re.search(r"^#define LEGACY_" + track + r"_DATABASE_VERSION (\d+)$", header, re.M)
    if not match:
        raise ValueError(f"Missing import version for {track}")
    return int(match[1])


def validate(cur, db, fields, maps=()):
    affected = HISTORY | set(maps)
    if set(CONTRACTS) != HISTORY or any(not keys <= fields.get(t, {}).keys() for t, keys in CONTRACTS.items()):
        raise ValueError("Missing or unrecognized historical migration or deployment tables")
    if "schema_family" in fields["db_version"]:
        raise ValueError("Already baselined. Start from a monolithic restore")
    cur.execute("""SELECT DATABASE(), IS_USED_LOCK(CONCAT('hs-layout:',DATABASE())) = CONNECTION_ID(),
                   (SELECT COUNT(*) FROM db_version), (SELECT COUNT(*) FROM hs_deploys WHERE active=1)""")
    if cur.fetchone() != (db, 1, 1, 0):
        raise ValueError("Expected locked offline restore, one version row and no active deployment")
    cur.execute("""SELECT COUNT(*) FROM information_schema.TRIGGERS WHERE TRIGGER_SCHEMA=%s
                   AND EVENT_OBJECT_TABLE IN %s""", (db, tuple(affected | {"db_version"})))
    if cur.fetchone()[0]:
        raise ValueError("Review triggers on version or deployment tables before rebasing")
    cur.execute("""SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
                   WHERE REFERENCED_TABLE_NAME IS NOT NULL AND
                   ((TABLE_SCHEMA=%s AND TABLE_NAME IN %s) OR
                    (REFERENCED_TABLE_SCHEMA=%s AND REFERENCED_TABLE_NAME IN %s))""",
                (db, tuple(affected), db, tuple(affected)))
    if cur.fetchone()[0]:
        raise ValueError("Deployment history has dependent foreign keys")
    # Old history names have no compatibility views. Reject dependencies instead of leaving invalid SQL.
    for catalog, schema, definition in (("VIEWS", "TABLE_SCHEMA", "VIEW_DEFINITION"),
                                         ("ROUTINES", "ROUTINE_SCHEMA", "ROUTINE_DEFINITION"),
                                         ("TRIGGERS", "TRIGGER_SCHEMA", "ACTION_STATEMENT")):
        cur.execute(f"SELECT {definition} FROM information_schema.{catalog} WHERE {schema}=%s", (db,))
        for body, in cur.fetchall():
            if body is None or any(re.search(r"\b" + name + r"\b", body, re.I) for name in affected):
                raise ValueError(f"Review {catalog} dependencies on historical tables")
    if "hs_content_holds" in fields:
        cur.execute("SELECT 1 FROM hs_content_holds WHERE name='deploy' LIMIT 1")
        if cur.fetchone():
            raise ValueError("Resolve the active deployment hold before import")


def install(cur, db, fields, maps, output, write_private):
    """The source dump remains the rollback record. Never clear other tables by pattern."""
    validate(cur, db, fields, maps)
    export_maps(cur, fields, maps, output / "legacy-reward-maps.json", write_private)
    if "hs_change_set_rows" in fields:
        # A change set uses a table name as part of its key. A collision must abort.
        for old, new in registry().items():
            if NON_CHARACTER.get(old) == "content":
                cur.execute("UPDATE hs_change_set_rows SET table_name=%s WHERE table_name=%s", (new, old))
    cur.execute("ALTER TABLE db_version ADD COLUMN schema_family VARCHAR(32) NOT NULL DEFAULT 'hailstone-v1'")
    for table in maps:
        cur.execute(f"DROP TABLE `{table}`")
    for table in sorted(HISTORY):
        cur.execute(f"TRUNCATE TABLE `{table}`")
    cur.execute("""INSERT INTO hs_migrations_applied
        (`set`,version,phase,state,applied_at,`release`,gtid_after)
        VALUES ('custom',1,'expand','applied',NOW(),'hailstone-v1','')""")
    cur.execute("UPDATE db_version SET version=1, bots_version=%s, custom_version=1",
                (1 if "bot_data" in fields else 0,))


def verify(cur, layout):
    cur.execute("SELECT version,bots_version,custom_version,schema_family FROM db_version")
    if tuple(cur.fetchall()) != ((1, int("bot_data" in layout), 1, "hailstone-v1"),):
        raise ValueError("Invalid Hailstone baseline")
    cur.execute("SELECT `set`,version,phase,state,`release` FROM schema_migrations")
    if tuple(cur.fetchall()) != (("custom", 1, "expand", "applied", "hailstone-v1"),):
        raise ValueError("Unexpected migration history after conversion")
    for t in ("releases", "deployments", "deployment_steps"):
        cur.execute(f"SELECT 1 FROM `{t}` LIMIT 1")
        if cur.fetchone():
            raise ValueError(f"Old deployment records found in {t}")
    cur.execute("SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME IN %s",
                (tuple(HISTORY | ID_MAPS.keys()),))
    if cur.fetchone():
        raise ValueError("Historical control table or alias remains")
