"""Offline checks for SQL applied to a monolithic copy before the role split."""

import importlib.util
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("hs_legacy_schema", ROOT / "utils/db/hs_legacy_schema.py")
legacy = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(legacy)
plan = legacy.plan_legacy_schema


def pet_columns():
    return {
        "char_id": "int(11)", "pet": "int(11)", "slot": "int(11)", "spell_id": "int(11)",
        "caster_level": "int(11)", "castername": "varchar(64)", "ticsremaining": "int(11)",
        "counters": "int(11)", "numhits": "int(11)", "rune": "int(11)", "instrument_mod": "tinyint unsigned",
    }


class LegacySchemaTest(unittest.TestCase):
    def test_inventory_and_snapshots_separate_guid_checks(self):
        inventory = {"character_id": "int", "slot_id": "mediumint", "item_id": "int"}
        snapshots = {"time_index": "int", "charid": "int", "slotid": "mediumint", "itemid": "int"}
        columns = {"inventory": inventory, "inventory_snapshots": snapshots}
        self.assertEqual(plan(columns, 9328), [])
        self.assertEqual(len(plan(columns, 9407)), 2)
        inventory["guid"] = "bigint(20) unsigned"
        self.assertEqual(plan(columns, 9407), [
            "ALTER TABLE `inventory_snapshots` ADD COLUMN `guid` BIGINT UNSIGNED NULL DEFAULT 0"
        ])
        snapshots["guid"] = "bigint unsigned"
        self.assertEqual(plan(columns, 9407), [])

    def test_9407_snapshot_column_names_keep_values_and_keys(self):
        snapshot = dict(time_index="int", character_id="int", slot_id="int", item_id="int",
                        augment_six="mediumint", ornament_icon="int", guid="bigint unsigned")
        stmt, = plan({"inventory_snapshots": snapshot}, 9407)
        for old, new in [("character_id", "charid"), ("item_id", "itemid"), ("slot_id", "slotid"),
                         ("augment_six", "augslot6"), ("ornament_icon", "ornamenticon")]:
            self.assertIn(f"RENAME COLUMN `{old}` TO `{new}`", stmt)
        self.assertNotIn("guid", stmt)
        snapshot["slotid"] = "int"
        with self.assertRaisesRegex(ValueError, "both slot_id and slotid"):
            plan({"inventory_snapshots": snapshot}, 9407)

    def test_9329_checks_individual_spell_types_even_if_one_already_matches(self):
        columns = {
            "character_spells": {"spell_id": "int(11)"},
            "character_memmed_spells": {"spell_id": "smallint(6) unsigned"},
            "blocked_spells": {"spellid": "int unsigned"},
        }
        self.assertEqual(plan(columns, 9329), [
            "ALTER TABLE `blocked_spells` MODIFY COLUMN `spellid` INT NULL",
            "ALTER TABLE `character_memmed_spells` MODIFY COLUMN `spell_id` INT NOT NULL DEFAULT 0",
        ])

    def test_spell_targets_match_upstream_manifest(self):
        manifest = (ROOT / "utils/db/legacy/database_update_manifest.h").read_text(encoding="utf-8")
        spell = manifest.split(".version = 9329,", 1)[1].split(".version = 9330,", 1)[0]
        entries = re.findall(r"ALTER TABLE (?:IF EXISTS )?`(\w+)` MODIFY COLUMN `(\w+)` INTEGER (.*?);", spell)
        self.assertEqual({table: (col, "INT " + tail) for table, col, tail in entries}, legacy._SPELL_IDS)

    def test_spell_buckets_keep_long_text_and_single_column_key(self):
        source = {"spell_buckets": {"spellid": "bigint(11) unsigned", "key": "varchar(100)", "value": "text"}}
        stmt, = plan(source, 9407, ("spellid",))
        self.assertIn("CHANGE COLUMN `spellid` `spell_id` INT NOT NULL", stmt)
        self.assertIn("RENAME COLUMN `value` TO `bucket_value`", stmt)
        self.assertIn("RENAME COLUMN `key` TO `bucket_name`", stmt)
        self.assertIn("ADD COLUMN `bucket_comparison` TINYINT UNSIGNED NOT NULL DEFAULT 0", stmt)
        self.assertNotIn("PRIMARY KEY", stmt)
        self.assertNotIn("varchar", stmt.lower())
        self.assertIn("ADD PRIMARY KEY (`spell_id`)", plan(source, 9407, ())[0])
        for key in (None, ("spellid", "key"), ("key",)):
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "primary key"):
                plan(source, 9407, key)
        final = {"spell_buckets": {"spell_id": "int", "bucket_name": "varchar(100)", "bucket_value": "text",
                                   "bucket_comparison": "tinyint unsigned"}}
        self.assertEqual(plan(final, 9407, ("spell_id",)), [])
        source["spell_buckets"]["bucket_value"] = "varchar(100)"
        with self.assertRaisesRegex(ValueError, "both value and bucket_value"):
            plan(source, 9407, ("spellid",))

    def test_legacy_pet_shape_preserves_slot_owner_caster_and_rune(self):
        alter, copy, finish = plan({"character_pet_buffs": pet_columns()}, 9407)
        self.assertIn("CHANGE COLUMN `char_id` `character_id` INT UNSIGNED NOT NULL", alter)
        self.assertIn("CHANGE COLUMN `slot` `slot_id` TINYINT UNSIGNED NOT NULL", alter)
        self.assertIn("RENAME COLUMN `castername` TO `caster_name`", alter)
        self.assertIn("CHANGE COLUMN `rune` `melee_rune`", alter)
        self.assertIn("ADD COLUMN `magic_rune`", alter)
        self.assertIn("MODIFY COLUMN `instrument_mod`", alter)
        self.assertIn("= `ticsremaining` WHERE `__hs_9330_initialduration` IS NULL", copy)
        self.assertIn("CHANGE COLUMN `__hs_9330_initialduration` `initialduration`", finish)

    def test_no_overwrite_of_existing_durations_or_reapplication(self):
        character = {"spell_id": "int", "ticsremaining": "int", "dot_rune": "int(10) unsigned",
                     "initialduration": "int(11)"}
        merc = {"SpellId": "int", "TicsRemaining": "int(11)", "dot_rune": "int unsigned"}
        tables = {"character_buffs": character, "merc_buffs": merc}
        start, copy, end = plan(tables, 9407)
        self.assertIn("ADD COLUMN `instrument_mod` INT UNSIGNED NOT NULL DEFAULT 10", start)
        self.assertIn("= `TicsRemaining`", copy)
        self.assertIn("`InitialDuration` INT NOT NULL DEFAULT 0", end)
        merc.update(instrument_mod="int unsigned", __hs_9330_initialduration="int(11)")
        self.assertEqual(plan(tables, 9407), [copy, end])
        merc["InitialDuration"] = merc.pop("__hs_9330_initialduration")
        self.assertEqual(plan(tables, 9407), [])

    def test_refuse_ambiguous_or_incompatible_columns(self):
        for extra in ({"character_id": "int"}, {"caster_name": "varchar(64)"}, {"slot_id": "int"},
                      {"melee_rune": "int"}, {"SLOT": "int"}, {"castername": "blob"}, {"slot": "varchar(10)"},
                      {"initialduration": "int", "__hs_9330_initialduration": "int"}):
            with self.subTest(extra=extra), self.assertRaisesRegex(ValueError, "character_pet_buffs"):
                plan({"character_pet_buffs": {**pet_columns(), **extra}}, 9407)
        with self.assertRaisesRegex(ValueError, "missing required column"):
            plan({"inventory": {"charid": "int"}}, 9407)

    def test_only_known_identifiers_are_emitted(self):
        self.assertEqual(plan({"unknown`s": {"spell_id": "int"}}, 9407), [])
        with self.assertRaisesRegex(ValueError, "expected an integer"):
            plan({"character_spells": {"spell_id": "int; DROP TABLE inventory"}}, 9407)


if __name__ == "__main__":
    unittest.main()
