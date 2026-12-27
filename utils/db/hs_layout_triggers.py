"""Reviewed trigger relocation for an offline MariaDB staging copy.

MariaDB cannot rename a table across schemas with its triggers attached.
Capture the complete definitions before DDL. SQL references inside a trigger
are deliberately left to its reviewer, including unqualified references whose
default schema changes. The review file is private and contains executable SQL.

Source: https://mariadb.com/docs/server/server-usage/triggers-events/triggers/create-trigger
"""

from __future__ import annotations

import hashlib
import json
from collections import defaultdict

_FIELDS = ("schema", "table", "name", "timing", "event", "action_order", "body",
           "sql_mode", "charset", "collation", "database_collation", "definer")
_QUERY = """
SELECT TRIGGER_SCHEMA, EVENT_OBJECT_TABLE, TRIGGER_NAME, ACTION_TIMING,
       EVENT_MANIPULATION, ACTION_ORDER, ACTION_STATEMENT, SQL_MODE,
       CHARACTER_SET_CLIENT, COLLATION_CONNECTION, DATABASE_COLLATION, DEFINER
  FROM information_schema.TRIGGERS
 WHERE TRIGGER_SCHEMA = %s
"""
_READ_SESSION = "SELECT @@SESSION.sql_mode, @@SESSION.character_set_client, @@SESSION.collation_connection"
_SET_SESSION = "SET @@SESSION.sql_mode=%s, @@SESSION.character_set_client=%s, @@SESSION.collation_connection=%s"


def _ident(value):
    if not value or "\0" in value:
        raise ValueError("Invalid trigger identifier")
    return "`" + value.replace("`", "``") + "`"


def _order(r):
    return r["schema"], r["table"], r["timing"], r["event"], r["action_order"]


def _inventory(cursor, db_name, targets):
    if targets is None:
        cursor.execute(_QUERY, (db_name,))
    elif targets:
        cursor.execute(_QUERY + " AND EVENT_OBJECT_TABLE IN %s", (db_name, tuple(sorted(targets))))
    else:
        return []
    result = []
    for row in cursor.fetchall():
        r = dict(zip(_FIELDS, row))
        if targets is not None and r["table"] not in targets:
            continue
        if r["schema"] != db_name or not r["body"] or not r["definer"] or None in row:
            raise ValueError("Unreadable trigger metadata. Check TRIGGER privileges on the staging schema.")
        if r["timing"] not in ("BEFORE", "AFTER") or r["event"] not in ("INSERT", "UPDATE", "DELETE"):
            raise ValueError("Unsupported trigger timing or event")
        r["target"] = db_name if targets is None else targets[r["table"]]
        r["action_order"] = int(r["action_order"])
        result.append(r)
    if len({_order(r) for r in result}) != len(result):
        raise ValueError("Ambiguous trigger order")
    return sorted(result, key=_order)


def load_triggers(cursor, db_name: str, moved: dict[str, str], renames=None) -> list[dict]:
    """Bind approval to both the destination schema and any changed base name."""
    renames = renames or {}
    targets = {t: dest for t, dest in moved.items() if dest != db_name or t in renames}
    records = _inventory(cursor, db_name, targets)
    for r in records:
        if r["table"] in renames:
            r["target_table"] = renames[r["table"]]
    return records


def _fingerprint(record):
    canonical = json.dumps(record, sort_keys=True, separators=(",", ":"))
    return hashlib.sha256(canonical.encode("utf-8")).hexdigest()


def trigger_receipt(cur, schemas: list[str]) -> list[str]:
    """Hash the final trigger inventory for repeat verification without storing its SQL."""
    return sorted(_fingerprint(r) for db in schemas for r in _inventory(cur, db, None))


def review_template(records: list[dict]) -> dict:
    return {
        "format": 1,
        "triggers": [
            {**r, "fingerprint": _fingerprint(r), "replacement_body": r["body"], "approved": False}
            for r in records
        ],
    }


def _reviewed(records, review):
    if not records and review is None:
        return {}
    if not isinstance(review, dict) or review.get("format") != 1 or not isinstance(review.get("triggers"), list):
        raise ValueError("Trigger review missing or unsupported. Generate a fresh trigger review.")
    pending = {_fingerprint(r): r for r in records}
    if len(pending) != len(records):
        raise ValueError("Duplicate source triggers")
    bodies = {}
    for i, row in enumerate(review["triggers"], 1):
        if not isinstance(row, dict) or not isinstance(row.get("fingerprint"), str):
            raise ValueError(f"Invalid trigger review entry {i}")
        original = pending.pop(row["fingerprint"], None)
        if original is None or any(row.get(key) != value for key, value in original.items()):
            raise ValueError(f"Stale, duplicate or unexpected trigger review entry {i}")
        body = row.get("replacement_body")
        if row.get("approved") is not True or not isinstance(body, str) or not body.strip() or "\0" in body:
            raise ValueError(f"Trigger review entry {i} needs an approved, nonempty replacement body")
        bodies[row["fingerprint"]] = body
    if pending:
        raise ValueError("Trigger review is incomplete")
    return bodies


def validate_triggers(records: list[dict], review: dict | None) -> None:
    """Call before any changes. Approvals bind to definitions and destination."""
    bodies = _reviewed(records, review)
    for r in records:
        _create_sql(r, bodies[_fingerprint(r)])


def _read_back(cursor, records):
    by_schema = defaultdict(dict)
    for r in records:
        by_schema[r["schema"]][r["table"]] = r["target"]
    return sorted((row for db, targets in by_schema.items()
                   for row in _inventory(cursor, db, targets)), key=_order)


def detach_triggers(cursor, records: list[dict]) -> None:
    """After validation, recheck for source drift immediately before the drops."""
    # target_table is a reviewed instruction, not a source metadata column.
    originals = [{k: v for k, v in r.items() if k != "target_table"} for r in records]
    if _read_back(cursor, records) != sorted(originals, key=_order):
        raise ValueError("Trigger definitions changed since the review")
    for r in records:
        try:
            cursor.execute(f"DROP TRIGGER {_ident(r['schema'])}.{_ident(r['name'])}")
        except Exception:
            raise ValueError("Trigger detach failed. Discard the staging copy before retrying.") from None


def _create_sql(r, body):
    user, sep, host = r["definer"].rpartition("@")
    if not sep or not user or not host:
        raise ValueError("A trigger requires a supported user@host definer")
    schema = _ident(r["target"])
    ddl = (f"CREATE DEFINER={_ident(user)}@{_ident(host)} TRIGGER {schema}.{_ident(r['name'])} "
           f"{r['timing']} {r['event']} ON {schema}.{_ident(r.get('target_table', r['table']))} FOR EACH ROW {body}")
    # PyMySQL normally encodes SQL with the connection's initial encoding. We
    # change character_set_client per trigger, so supply non-ASCII SQL as bytes.
    if ddl.isascii():
        return ddl
    codec = {"utf8": "utf-8", "utf8mb3": "utf-8", "utf8mb4": "utf-8", "latin1": "cp1252"}.get(r["charset"])
    if not codec:
        raise ValueError("Unsupported trigger client charset for non-ASCII SQL")
    try:
        return ddl.encode(codec)
    except UnicodeEncodeError:
        raise ValueError("Trigger text is unrepresentable in the original client charset") from None


def attach_triggers(cursor, records: list[dict], review: dict | None) -> None:
    """Restore in ACTION_ORDER, then compare all metadata plus reviewed bodies."""
    bodies = _reviewed(records, review)
    if not records:
        return
    # A trigger body may be a compound statement. Never allow a second query
    # to follow it in the same PyMySQL execute call.
    if cursor.connection.client_flag & (1 << 16):  # CLIENT.MULTI_STATEMENTS
        raise ValueError("Trigger restoration requires a single-statement connection")
    cursor.execute(_READ_SESSION)
    old = cursor.fetchone()
    expected = []
    try:
        # MariaDB appends each new trigger for a timing and event. Recreating
        # the full set in original order avoids inventing FOLLOWS references.
        for r in sorted(records, key=_order):
            body = bodies[_fingerprint(r)]
            ddl = _create_sql(r, body)
            cursor.execute(_SET_SESSION, (r["sql_mode"], r["charset"], r["collation"]))
            cursor.execute(ddl)
            actual = {**r, "schema": r["target"], "body": body}
            actual["table"] = actual.pop("target_table", r["table"])
            expected.append(actual)
    except Exception:
        # Server diagnostics can echo the body, literals and account names.
        raise ValueError("Trigger restore failed. Check reviewed SQL and definer privileges on the copy.") from None
    finally:
        cursor.execute(_SET_SESSION, old)
    if _read_back(cursor, expected) != sorted(expected, key=_order):
        raise ValueError("Restored trigger definitions or order differ from the review")
