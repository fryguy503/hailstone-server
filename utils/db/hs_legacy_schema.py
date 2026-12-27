"""Plan repairs for EQEmu branches whose migration numbers overlap Hailstone's.

The caller inventories INFORMATION_SCHEMA.COLUMNS (table -> column -> column_type)
and applies the returned statements ONLY on a stopped, disposable monolithic copy
using STRICT_ALL_TABLES and abort-on-error. Numeric conversions, including signed
spell IDs and smaller pet slots, must fail rather than clamp out-of-range values.
No statement changes db_version. World still owns its regular migration tracks.
"""

from __future__ import annotations

import re
from collections.abc import Mapping


# common/database/database_update_manifest.h, entry 9329. Check every column,
# since a single character_spells probe misses partially applied conversions.
_SPELL_IDS = {
    "blocked_spells": ("spellid", "INT NULL"),
    "character_buffs": ("spell_id", "INT NOT NULL"),
    "character_memmed_spells": ("spell_id", "INT NOT NULL DEFAULT 0"),
    "character_spells": ("spell_id", "INT NOT NULL DEFAULT 0"),
    "damageshieldtypes": ("spellid", "INT NOT NULL DEFAULT 0"),
    "ldon_trap_templates": ("spell_id", "INT NOT NULL DEFAULT 0"),
    "merc_buffs": ("SpellId", "INT NOT NULL DEFAULT 0"),
    "merc_spell_list_entries": ("spell_id", "INT NOT NULL"),
    "npc_spells_entries": ("spellid", "INT NOT NULL DEFAULT 0"),
    "spell_buckets": ("spell_id", "INT NOT NULL"),
}
# SaveCharacterInvSnapshot in zone/zonedb.cpp uses different column names
# on each side of the copy. Some forks applied inventory's renames to both.
_SNAPSHOT_KEYS = {"charid": "character_id", "slotid": "slot_id", "itemid": "item_id"}
_SNAPSHOT_ALIASES = {
    **_SNAPSHOT_KEYS,
    "ornamenticon": "ornament_icon",
    "ornamentidfile": "ornament_idfile",
    **{f"augslot{i}": f"augment_{n}" for i, n in enumerate(("one", "two", "three", "four", "five", "six"), 1)},
}
_BUFFS = {"character_buffs", "merc_buffs", "character_pet_buffs"}
_UINT = "INT UNSIGNED NOT NULL DEFAULT 0"
_INSTRUMENT = "INT UNSIGNED NOT NULL DEFAULT 10"
_INTEGER = re.compile(r"(?:tiny|small|medium|big)?int(?: unsigned)?")


def _integer_type(sql_type: str) -> str:
    # Display width is not precision. Never interpolate a source type into SQL.
    return re.sub(r"\(\d+\)", "", sql_type.lower()).removesuffix(" signed")


class _Table:
    """Accumulate one ALTER per table, with a second only for duration backfill."""

    def __init__(self, name: str, columns: Mapping[str, str]):
        self.name = name
        self.columns = {key.lower(): value for key, value in columns.items()}
        if len(columns) != len(self.columns):
            raise ValueError(f"{name}: duplicate column names ignoring case")
        self.changes: list[str] = []
        self.backfill: list[str] = []

    def require(self, column: str) -> str:
        if column.lower() not in self.columns:
            raise ValueError(f"{self.name}: missing required column {column}")
        return self.columns[column.lower()]

    def source(self, column: str, legacy: str | None) -> str:
        if legacy and legacy.lower() in self.columns:
            if column.lower() in self.columns:
                raise ValueError(f"{self.name}: both {legacy} and {column} exist, reconcile before converting")
            return legacy
        return column

    def integer(self, column: str, definition: str, *, legacy: str | None = None, add: bool = False):
        old = self.source(column, legacy)
        if add and old.lower() not in self.columns:
            self.changes.append(f"ADD COLUMN `{column}` {definition}")
            return

        before = _integer_type(self.require(old))
        if not _INTEGER.fullmatch(before):
            raise ValueError(f"{self.name}.{old}: expected an integer, review the source type")
        expected = definition.partition(" NOT NULL")[0].partition(" NULL")[0].lower()
        if old != column:
            self.changes.append(f"CHANGE COLUMN `{old}` `{column}` {definition}")
        elif before != expected:
            self.changes.append(f"MODIFY COLUMN `{column}` {definition}")

    def inventory(self):
        if self.name == "inventory":
            for column in _SNAPSHOT_KEYS.values():
                self.require(column)
        else:
            self.require("time_index")
            for column, alias in _SNAPSHOT_ALIASES.items():
                source = self.source(column, alias)
                if source == alias:
                    self.changes.append(f"RENAME COLUMN `{alias}` TO `{column}`")
                elif column in _SNAPSHOT_KEYS:
                    self.require(column)
        self.integer("guid", "BIGINT UNSIGNED NULL DEFAULT 0", add=True)

    def spell_buckets(self, primary_key: tuple[str, ...] | None):
        # The 9131 table has a PK on spellid. A CHANGE preserves that index.
        # A missing key is safe to add only if the existing IDs are unique:
        # plain ADD PRIMARY KEY aborts on duplicates, never silently drops rows.
        name, definition = _SPELL_IDS[self.name]
        source = self.source(name, "spellid")
        if primary_key is None or tuple(k.lower() for k in primary_key) not in ((), (source,)):
            raise ValueError("spell_buckets: review the primary key before converting")
        self.integer(name, definition, legacy="spellid")
        # Migration 9282's varchar(100) latin1 conversion could truncate long
        # values or replace Unicode text. Rename only, preserving NULLs too.
        for old, new in (("key", "bucket_name"), ("value", "bucket_value")):
            field = self.source(new, old)
            if not self.require(field).lower().startswith(("varchar(", "char(", "text", "mediumtext", "longtext")):
                raise ValueError(f"spell_buckets.{field}: expected a text column")
            if field == old:
                self.changes.append(f"RENAME COLUMN `{old}` TO `{new}`")
        self.integer("bucket_comparison", "TINYINT UNSIGNED NOT NULL DEFAULT 0", add=True)
        if not primary_key:
            self.changes.append("ADD PRIMARY KEY (`spell_id`)")

    def pet(self):
        self.require("pet")
        self.require("spell_id")
        self.integer("character_id", "INT UNSIGNED NOT NULL", legacy="char_id")
        self.integer("slot_id", "TINYINT UNSIGNED NOT NULL", legacy="slot")
        self.integer("caster_level", "TINYINT UNSIGNED NOT NULL")
        caster = self.source("caster_name", "castername")
        if not self.require(caster).lower().startswith(("varchar(", "char(")):
            raise ValueError(f"{self.name}.{caster}: expected a character column")
        if caster == "castername":
            # Preserve the original text length, character set, collation and values.
            self.changes.append("RENAME COLUMN `castername` TO `caster_name`")
        for column in ("counters", "numhits"):
            self.integer(column, _UINT)
        self.integer("melee_rune", _UINT, legacy="rune")
        self.integer("magic_rune", _UINT, add=True)
        self.integer("persistent", "TINYINT UNSIGNED NOT NULL DEFAULT 0", add=True)
        for column in ("caston_x", "caston_y", "caston_z", "ExtraDIChance"):
            self.integer(column, "INT NOT NULL DEFAULT 0", add=True)

    def buffs(self):
        if self.name == "character_pet_buffs":
            self.pet()
        self.integer("dot_rune", _UINT, add=self.name == "character_pet_buffs")
        if self.name != "character_buffs":
            self.integer("instrument_mod", _INSTRUMENT, add=True)

        # Use a nullable marker until the data copy completes. An interrupted
        # stage can retry without overwriting valid existing durations (even 0).
        ticks = "TicsRemaining" if self.name == "merc_buffs" else "ticsremaining"
        duration = "InitialDuration" if self.name == "merc_buffs" else "initialduration"
        marker = "__hs_9330_initialduration"
        if not _INTEGER.fullmatch(_integer_type(self.require(ticks))):
            raise ValueError(f"{self.name}.{ticks}: expected integer ticks")
        if self.source(duration, marker) == marker:
            if _integer_type(self.require(marker)) != "int":
                raise ValueError(f"{self.name}: unexpected type for {marker}")
        elif duration.lower() in self.columns:
            self.integer(duration, "INT NOT NULL DEFAULT 0")
            return
        else:
            self.changes.append(f"ADD COLUMN `{marker}` INT NULL AFTER `{ticks}`")

        self.backfill = [
            f"UPDATE `{self.name}` SET `{marker}` = `{ticks}` WHERE `{marker}` IS NULL",
            f"ALTER TABLE `{self.name}` CHANGE COLUMN `{marker}` `{duration}` INT NOT NULL DEFAULT 0",
        ]

    def sql(self) -> list[str]:
        statements = []
        if self.changes:
            statements.append(f"ALTER TABLE `{self.name}` " + ", ".join(self.changes))
        return statements + self.backfill


def spell_bucket_key(cur, db: str) -> tuple[str, ...]:
    cur.execute("""
        SELECT COLUMN_NAME FROM information_schema.STATISTICS
        WHERE TABLE_SCHEMA=%s AND TABLE_NAME='spell_buckets' AND INDEX_NAME='PRIMARY'
        ORDER BY SEQ_IN_INDEX
    """, (db,))
    return tuple(column for column, in cur.fetchall())


def plan_legacy_schema(columns: Mapping[str, Mapping[str, str]], server_version: int,
                       bucket_key: tuple[str, ...] | None = None) -> list[str]:
    """Return unqualified SQL statements in order for the staging schema only.

    Existing EQEmu servers through 9328 use the normal updater. Starting at
    9329 a stock migration may have another meaning, and the 9407 branch can
    skip both spell/buff work and the inventory GUID addition in 9283.
    """
    if server_version < 9329:
        return []

    plan = []
    inventories = {"inventory", "inventory_snapshots"}
    for name in sorted(_SPELL_IDS.keys() | inventories | _BUFFS):
        if name not in columns:
            continue  # Optional tables, including mercenaries, may be absent.
        table = _Table(name, columns[name])
        if name in inventories:
            table.inventory()
        if name == "spell_buckets":
            table.spell_buckets(bucket_key)
        elif name in _SPELL_IDS:
            table.integer(*_SPELL_IDS[name])
        if name in _BUFFS:
            table.buffs()
        plan.extend(table.sql())
    return plan
