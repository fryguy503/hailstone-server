"""Offline checks for forks with independently numbered migrations."""

import re
import hs_names
from pathlib import Path


def repair_extras(columns, version):
    """Match stock 9327/9328 and the numeric bazaar serial used by Hailstone."""
    changes = []
    for table, field, definition, after, since in (
        ("character_stats_record", "heal_amount", "INT NULL DEFAULT 0", "spell_damage", 9327),
        ("character_parcels", "evolve_amount", "INT UNSIGNED NOT NULL DEFAULT 0", "quantity", 9328),
        ("character_parcels_containers", "evolve_amount", "INT UNSIGNED NOT NULL DEFAULT 0", "quantity", 9328),
    ):
        if version >= since and table in columns and field not in columns[table]:
            if after not in columns[table]:
                raise ValueError(f"Unsupported {table} layout")
            changes.append(f"ALTER TABLE `{table}` ADD COLUMN `{field}` {definition} AFTER `{after}`")
    trader = columns.get("trader", {})
    if "item_unique_id" in trader and version >= 9329:
        alters = []
        aliases = {"char_id": "character_id"}
        for n, word in enumerate(("one", "two", "three", "four", "five", "six"), 1):
            aliases[f"aug_slot_{n}"] = f"augment_{word}"
        for new, old in aliases.items():
            if (old in trader) == (new in trader):
                raise ValueError(f"Expected one of trader.{old} and trader.{new}")
            if old in trader:
                alters.append(f"RENAME COLUMN `{old}` TO `{new}`")
        if "item_sn" not in trader:
            # Never derive an inventory association by casting a fork-specific
            # string ID. The caller must refuse pending listings first.
            alters += ["ADD COLUMN item_sn INT UNSIGNED NOT NULL DEFAULT 0",
                       "ADD INDEX idx_trader_item_sn (item_sn)"]
        if alters:
            changes.append("ALTER TABLE `trader` " + ", ".join(alters))
    return changes


def repository_gaps(columns):
    """Check names used in generated SQL, independently of db_version.

    Absent optional systems (for example bots) are omitted. Hailstone's
    native updater and engine DDL checks own missing tables, types and keys.
    """
    base = Path(__file__).resolve().parents[2] / "common/repositories/base"
    source_names = {physical: old for old, physical in hs_names.registry().items()}
    checked = 0
    gaps = {}
    for path in sorted(base.glob("base_*_repository.h")):
        source = path.read_text(encoding="utf-8")
        match = re.search(r'TableName\(\)\s*\{\s*return std::string\("([a-z0-9_]+)"\);', source)
        if not match:
            raise ValueError(f"Review generated table name in {path.name}")
        table = source_names.get(match[1], match[1])
        if table not in columns:
            continue
        block = re.search(r'\bColumns\(\)\s*\{\s*return\s*\{(.*?)\};', source, re.S)
        if not block or not re.fullmatch(r'[\s",`a-zA-Z0-9_]+', block[1]):
            raise ValueError(f"Review changed repository column list for {table}")
        checked += 1
        expected = re.findall(r'"`?([a-zA-Z0-9_]+)`?"', block[1])
        have = {k.lower() for k in columns[table]}
        if missing := [c for c in expected if c.lower() not in have]:
            gaps[table] = missing
    if checked < 3:
        raise ValueError("Too few generated repositories found, check the source tree")
    return checked, gaps
