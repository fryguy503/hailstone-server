"""Offline unit tests and optional MariaDB rehearsal of the four-schema converter."""
import contextlib
import csv
import io
import json
import os
import re
import subprocess
import sys
from pathlib import Path
import tempfile
import unittest
from unittest import mock
from uuid import uuid4

import hs_layout as h


class PlanTest(unittest.TestCase):
    def test_ownership(self):
        cases = {
            "character": "character_data character_corpses object_contents inventory trader "
                         "guild_bank buyer account hs_character_online custom_table",
            "runtime": "dynamic_zones respawn_times runtime_data_buckets hs_admin_sessions instance_list",
            "logs": "hs_audit_log player_event_logs qs_player_trade_log spire_crash_reports",
            "content": "items merc_types bot_starting_items npc_types hs_quest zone quest_scripts",
        }
        expected = {t: role for role, tables in cases.items() for t in tables.split()}
        self.assertEqual(h.classify(expected), expected)

    def test_renames(self):
        registry = h.hs_names.registry()
        # Cover native repositories, mandatory character tables and custom expansion tables.
        expected = set()
        for source in (h.ROOT / "common/database_schema.h",
                       h.ROOT / "utils/db/legacy/database_update_manifest_custom.h"):
            expected.update(re.findall(r'(?:CREATE TABLE IF NOT EXISTS `|")(character_[a-z_]+)[`"]',
                                       source.read_text(encoding="utf-8")))
        for path in (h.ROOT / "common/repositories/base").glob("base_character_*_repository.h"):
            expected.update(re.findall(r'TableName\(\)\s*\{\s*return std::string\("(character_[a-z_]+)"',
                                       path.read_text(encoding="utf-8")))
        expected.discard("character_id")
        self.assertFalse(expected - registry.keys())
        layout = h.classify(["inventory", "character_inventory", "character_spells", "spells_new",
                             "character_tasks", "tasks", "character_custom"])
        changes = h.hs_names.renames(layout)
        self.assertEqual(changes, {"character_inventory": "legacy_inventory", "character_spells": "spellbook",
                                   "character_tasks": "task_progress", "spells_new": "spells"})
        self.assertIn(("content", "spells_new", "content", "spells"), list(h.hs_names.aliases(layout, changes)))
        for target in ("Spellbook", "spellbook"):
            with self.assertRaisesRegex(ValueError, "occupied"):
                h.hs_names.renames(layout, [target])
        with self.assertRaisesRegex(ValueError, "occupied"):
            h.hs_names.renames(h.classify(["character_data", "characters"]))

    def test_merchant_and_storage_names(self):
        names = {
            "merchantlist": ("content", "merchant_stock"),
            "merchantlist_temp": ("runtime", "merchant_resale_stock"),
            "merc_inventory": ("content", "merc_equipment_templates"),
            "sharedbank": ("character", "shared_bank"),
            "object_contents": ("character", "world_container_items"),
        }
        layout = h.classify(names)
        self.assertEqual(layout, {t: role for t, (role, _) in names.items()})
        changes = h.hs_names.renames(layout)
        self.assertEqual(changes, {t: new for t, (_, new) in names.items()})
        aliases = set(h.hs_names.aliases(layout, changes))
        self.assertEqual(aliases, {(view, old, role, new)
                                   for old, (role, new) in names.items() for view in {"character", role}})
        with self.assertRaisesRegex(ValueError, "Unexpected owner"):
            h.hs_names.renames({"merchantlist_temp": "character"})
        with self.assertRaisesRegex(ValueError, "occupied"):
            h.hs_names.renames(h.classify(["sharedbank", "shared_bank"]))

    def test_content_change_set_names(self):
        cur = mock.Mock()
        with mock.patch.object(h.hs_baseline, "validate"):
            h.hs_baseline.install(cur, "player", {"hs_change_set_rows": {}}, [], Path("."), mock.Mock())
        migrated = {call.args[1] for call in cur.execute.call_args_list
                    if call.args[0].startswith("UPDATE hs_change_set_rows")}
        self.assertEqual(migrated, {("merchant_stock", "merchantlist"), ("spells", "spells_new"),
                                    ("merc_equipment_templates", "merc_inventory")})

    def test_schema_guards(self):
        for db, prefix in [("x_runtime", "x"), ("x_CONTENT", "x"), ("mysql", "x"),
                           ("db", "a" * 60), ("db", "x.y"), ("db", ""), ("db", "db`")]:
            with self.assertRaises(ValueError):
                h.names(db, prefix)
        with self.assertRaises(ValueError):
            h.classify(["Items"])
        with self.assertRaises(ValueError):
            h.check_unsplit({"server": {"database": {}}}, {"database": {"logs_schema": "old"}})

    def test_index_review(self):
        keys = {"PRIMARY": (0, ["id", "slot"]), "old": (1, ["id"]), "unique_id": (0, ["id"])}
        notes = h.hs_review.index_review(keys)
        self.assertIn("old prefix of PRIMARY", notes)
        self.assertNotIn("unique_id prefix of", notes)
        self.assertEqual(h.hs_review.index_review({"first": (1, ["a"]), "second": (1, ["a"])}),
                         "second same columns as first")

    def test_config_preserves_existing_values(self):
        source = {"server": {"database": {"host": "localhost", "db": "player", "port": 3306}},
                  "spire": {"launcher_start": True}}
        cfg, hs = h.config_for(source, {"testing": {}}, h.names("player", "new"))
        standalone, _ = h.config_for({"server": source["server"]}, {}, h.names("player", "new"))
        self.assertFalse({"web-admin", "spire"} & standalone.keys())
        self.assertNotIn("content_database", source["server"])
        self.assertEqual(cfg["server"]["content_database"]["db"], "new_content")
        self.assertFalse(cfg["spire"]["launcher_start"])
        self.assertFalse(hs["database"]["migrate_at_boot"])
        self.assertTrue(hs["database"]["compact_names"])
        self.assertEqual(hs["database"]["runtime_schema"], "new_runtime")
        self.assertEqual(hs["database"]["logs_schema"], "new_logs")
        self.assertIn("testing", hs)

    def test_manifest_layout_settings(self):
        cfg = {"server": {"database": {"host": "db", "port": 3306, "db": "player"}}}
        schemas = h.names("player", "new")
        h.verify_runtime(cfg, {}, {"format": 1, "schemas": schemas})
        staged, hs = h.config_for(cfg, {}, schemas)
        manifest = {"format": 2, "schemas": schemas}
        h.verify_runtime(staged, hs, manifest)
        for key, value in (("compact_names", "true"), ("runtime_schema", "wrong"), ("logs_schema", "wrong")):
            with mock.patch.dict(hs["database"], {key: value}), self.assertRaises(ValueError):
                h.verify_runtime(staged, hs, manifest)
        staged["server"]["content_database"]["db"] = "other"
        with self.assertRaises(ValueError):
            h.verify_runtime(staged, hs, manifest)

    def test_additive_repairs(self):
        cols = {"character_parcels": {"quantity": "int"},
                "character_stats_record": {"spell_damage": "int"}}
        self.assertEqual(len(h.repair_extras(cols, 9407)), 2)
        self.assertEqual(h.repair_extras(cols, 9326), [])
        with self.assertRaises(ValueError):
            h.repair_extras({"trader": {"item_unique_id": "varchar(16)"}}, 9407)


@unittest.skipUnless(os.getenv("HS_LAYOUT_TEST_CONNECTION"), "requires disposable MariaDB on loopback")
class MariaDbTest(unittest.TestCase):
    """Create only random schemas in a throwaway container. No connection to the game."""
    def setUp(self):
        import pymysql
        args = json.loads(Path(os.environ["HS_LAYOUT_TEST_CONNECTION"]).read_text(encoding="utf-8-sig"))
        self.assertEqual(args["host"], "127.0.0.1")
        self.assertNotIn("database", args)
        self.db = pymysql.connect(**args, autocommit=True, charset="utf8mb4", connect_timeout=5)
        self.addCleanup(self.db.close)
        self.cur = self.db.cursor()
        self.prefix = "hs_test_" + uuid4().hex[:16]
        self.player = self.prefix + "_characters"
        self.schemas = h.names(self.player, self.prefix)
        self.q(f"CREATE DATABASE {self.player} DEFAULT CHARACTER SET utf8mb4")
        self.addCleanup(self.cleanup)
        self.q(f"USE {self.player}")
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.runtime = Path(self.tmp.name)
        self.out = self.runtime / "out"
        self.review = self.runtime / "review.json"
        self.cfg = {"server": {"database": {"db": self.player, "host": args["host"], "port": args["port"],
                                            "username": args["user"], "password": args["password"]}}}
        self.fixture()

    def cleanup(self):
        for name in self.schemas.values():
            self.assertTrue(name.startswith(self.prefix + "_"))
            self.q(f"DROP DATABASE IF EXISTS {h.ident(name)}")

    def q(self, sql):
        self.cur.execute(sql)
        return self.cur.fetchall()

    def fixture(self):
        for stmt in (Path(__file__).parent / "tests/legacy.sql").read_text().split(";"):
            if stmt.strip():
                self.q(stmt)
        self.q("CREATE TABLE db_version (version INT, bots_version INT, custom_version INT)")
        self.q("INSERT INTO db_version VALUES (9407,0,0)")
        self.q("CREATE TABLE spell_buckets (spellid BIGINT UNSIGNED PRIMARY KEY, `key` VARCHAR(100), `value` TEXT)")
        self.q("INSERT INTO spell_buckets VALUES (12,'flag',REPEAT('a',200))")
        self.q("CREATE TABLE character_parcels (id INT PRIMARY KEY, quantity INT)")
        self.q("CREATE TABLE trader (id BIGINT PRIMARY KEY, character_id INT, item_unique_id VARCHAR(16), "
               "augment_one INT, augment_two INT, augment_three INT, augment_four INT, augment_five INT, augment_six INT)")
        self.q("CREATE TABLE hs_migrations_applied (`set` VARCHAR(16), version INT, state VARCHAR(16))")
        self.q("CREATE TABLE hs_quest (id INT PRIMARY KEY)")
        self.q("CREATE TABLE hs_quest_rule (id INT PRIMARY KEY, parent INT, FOREIGN KEY (parent) REFERENCES hs_quest(id))")
        self.q("INSERT INTO hs_quest VALUES (4)")
        self.q("INSERT INTO hs_quest_rule VALUES (1,4)")
        self.q("CREATE TABLE faction_list (id INT PRIMARY KEY) ENGINE=MyISAM")
        self.q("INSERT INTO faction_list VALUES (99)")
        self.q("CREATE TABLE saved_events (id INT PRIMARY KEY)")
        self.q("CREATE TABLE data_buckets (character_id INT, account_id INT, npc_id INT, bot_id INT)")
        for t in ("zone", "items", "account", "npc_types", "character_data", "runtime_data_buckets",
                  "dynamic_zone_members", "player_event_logs", "hs_content_meta", "hs_audit_log"):
            self.q(f"CREATE TABLE {t} (id INT PRIMARY KEY)")
            self.q(f"INSERT INTO {t} VALUES (1)")
        self.q("ALTER TABLE player_event_logs ADD character_id INT, ADD created_at DATETIME")
        self.q("CREATE TRIGGER keep_member AFTER INSERT ON dynamic_zone_members FOR EACH ROW "
               "INSERT INTO saved_events VALUES (NEW.id)")
        self.q("CREATE TRIGGER keep_member_two AFTER INSERT ON dynamic_zone_members FOR EACH ROW "
               "INSERT INTO saved_events VALUES (NEW.id + 100)")

    def invoke(self, mode, *opts):
        args = h.parser().parse_args([mode, "--runtime", str(self.runtime), *opts])
        with contextlib.redirect_stdout(io.StringIO()) as output:
            cfg, hs = h.read_runtime(self.out) if mode == "verify" else (self.cfg, {})
            h.run(self.cur, args, cfg, hs)
        return output.getvalue()

    def simulated_world(self, *args, **kwargs):
        # This fixture models World completing its migrations. No real server
        # starts, and the test exercises real DDL and data on either side.
        command = args[0][1]
        self.assertEqual(kwargs["cwd"].parent, self.out)
        cfg, hs = h.read_runtime(kwargs["cwd"])
        self.assertEqual(cfg["server"]["database"], self.cfg["server"]["database"])
        if command == "database:version":
            return mock.Mock(stdout=json.dumps(dict(database_version=h.target_versions()[0],
                                                    custom_database_version=h.target_versions()[1],
                                                    bots_database_version=0)))
        if command == "database:engine-ddl":
            self.assertEqual(hs["database"]["logs_schema"], self.schemas["logs"])
            self.assertEqual(cfg["server"]["content_database"]["db"], self.schemas["content"])
            return
        self.assertEqual(command, "database:updates")
        self.assertEqual(args[0][2:], ["--phase", "all", "--skip-backup", "--import-legacy", self.player])
        version = h.import_versions()[1]
        self.q(f"UPDATE db_version SET custom_version={version}")
        for n in range(1, version + 1):
            self.q(f"INSERT INTO hs_migrations_applied VALUES ('custom',{n},'applied')")
        self.q("ALTER TABLE hs_migrations_applied ADD phase VARCHAR(16), ADD applied_at DATETIME, "
               "ADD `release` VARCHAR(64), ADD gtid_after VARCHAR(255), ADD PRIMARY KEY (`set`,version)")
        self.q("CREATE TABLE hs_releases (sha VARCHAR(40), manifest TEXT, state VARCHAR(20), added_at DATETIME)")
        self.q("CREATE TABLE hs_deploys (id INT PRIMARY KEY, from_sha TEXT, to_sha TEXT, state VARCHAR(20), "
               "active INT, started_at DATETIME)")
        self.q("CREATE TABLE hs_deploy_steps (deploy_id INT, seq INT, phase TEXT, state TEXT, started_at DATETIME)")
        self.q("INSERT INTO hs_releases (sha) VALUES ('old')")
        self.q("INSERT INTO hs_deploys (id) VALUES (7)")
        self.q("INSERT INTO hs_deploy_steps (deploy_id) VALUES (7)")
        self.q("CREATE TABLE hs_backup_runs (id INT PRIMARY KEY)")
        self.q("INSERT INTO hs_backup_runs VALUES (11)")
        self.q("CREATE TABLE hs_process_events (id INT PRIMARY KEY)")
        # Complete stub tables only, never fill fields the bridge should repair.
        _, gaps = h.repository_gaps(h.columns(self.cur, self.player))
        for t, fields in gaps.items():
            for field in fields:
                self.assertNotIn(field, ("guid", "evolve_amount", "initialduration", "bucket_comparison", "item_sn"))
                self.q(f"ALTER TABLE {h.ident(t)} ADD {h.ident(field)} INT DEFAULT NULL")

    def test_conversion(self):
        self.q("CREATE TABLE __pr5119_reward_id_map (reward_id INT UNSIGNED PRIMARY KEY, "
               "source_type TINYINT UNSIGNED, legacy_reward_id BIGINT UNSIGNED)")
        self.q("INSERT INTO __pr5119_reward_id_map VALUES (7,1,18446744073709551615)")
        self.q("CREATE TABLE aa_actions (id INT PRIMARY KEY)")
        self.q("INSERT INTO aa_actions VALUES (42)")
        report = self.runtime / "tables.tsv"
        plan = json.loads(self.invoke("plan", "--prefix", self.prefix, "--export-triggers", str(self.review),
                                      "--table-report", str(report)))
        with report.open(encoding="utf-8") as f:
            inventory = {row["Source"]: row for row in csv.DictReader(f, delimiter="\t")}
        self.assertEqual(set(inventory), set(plan["layout"]))
        self.assertEqual(inventory["character_data"]["Base table"], "characters")
        self.assertEqual(inventory["character_data"]["Generated base"], "base_character_data_repository.h")
        self.assertGreater(int(inventory["character_data"]["Likely native files"]), 0)
        self.assertEqual(plan["triggers_requiring_review"], 2)
        self.assertGreater(len(plan["repairs"]), 5)
        self.assertIn("faction_list", plan["myisam"])
        self.assertEqual(plan["blockers"], [])
        self.assertEqual(len(plan["indexes"]), 2)
        self.assertEqual(plan["renames"]["character_data"], "characters")
        cmd = ["convert", "--prefix", self.prefix, "--out", str(self.out), "--offline-copy", self.player,
               "--review", str(self.review), "--world", __file__]
        with self.assertRaisesRegex(ValueError, "approved"):
            self.invoke(*cmd)
        self.assertNotIn("guid", h.columns(self.cur, self.player)["inventory"])
        review = json.loads(self.review.read_text())
        for rec in review["triggers"]:
            rec["approved"] = True
            rec["replacement_body"] = rec["body"].replace("saved_events", self.player + ".saved_events")
        self.review.write_text(json.dumps(review))
        with mock.patch.object(h.subprocess, "run", side_effect=self.simulated_world) as native:
            self.invoke(*cmd)
            self.assertEqual(native.call_count, 3)
        self.assertEqual(self.q("SELECT guid, item_id FROM inventory"), ((0, 101),))
        self.assertIn("characters", h.table_info(self.cur, self.player))
        self.assertNotIn("character_data", h.table_info(self.cur, self.player))
        self.assertEqual(self.q("SELECT id, spell_id FROM spellbook"), ((7, 80001),))
        # Same-schema invoker view check used by the hs-control transaction guard.
        self.assertEqual(self.q("""SELECT 1 FROM information_schema.VIEWS WHERE TABLE_SCHEMA=BINARY DATABASE()
            AND TABLE_NAME=BINARY 'character_data' AND IS_UPDATABLE='YES' AND SECURITY_TYPE='INVOKER'
            AND ALGORITHM='MERGE' AND BINARY SUBSTRING_INDEX(REPLACE(VIEW_DEFINITION,'`',''),' from ',-1)
            IN ('characters',CONCAT(DATABASE(),'.characters'))"""), ((1,),))
        self.assertFalse(h.snapshot_index(self.cur, self.player, h.columns(self.cur, self.player)))
        self.assertEqual(self.q("SELECT initialduration FROM character_buffs"), ((22,),))
        self.assertEqual(self.q("SELECT InitialDuration FROM merc_buffs"), ((45,),))
        self.assertEqual(self.q("SELECT character_id, slot_id, caster_name, melee_rune, initialduration "
                                "FROM character_pet_buffs"), ((7, 2, "Caster", 77, 13),))
        self.assertEqual(self.q("SELECT spell_id, LENGTH(bucket_value) FROM spell_buckets"), ((12, 200),))
        self.assertEqual(self.q("SELECT version, bots_version, custom_version, schema_family FROM db_version"),
                         ((1, 0, 1, "hailstone-v1"),))
        self.assertEqual(self.q("SELECT version, state FROM schema_migrations"), ((1, "applied"),))
        for name in ("releases", "deployments", "deployment_steps"):
            self.assertEqual(self.q("SELECT COUNT(*) FROM " + name), ((0,),))
        self.assertEqual(self.q("SELECT id FROM hs_backup_runs"), ((11,),))
        self.assertEqual(self.q("SELECT id FROM archive_aa_actions"), ((42,),))
        self.assertEqual(self.q("SELECT id FROM aa_actions"), ((42,),))
        maps = json.loads((self.out / "legacy-reward-maps.json").read_text())
        self.assertEqual(maps["__pr5119_reward_id_map"]["rows"], [[7, 1, 18446744073709551615]])
        self.assertNotIn("__pr5119_reward_id_map", h.columns(self.cur, self.player))
        self.q("UPDATE db_version SET schema_family='other'")
        with self.assertRaisesRegex(ValueError, "Invalid Hailstone baseline"):
            h.hs_baseline.verify(self.cur, plan["layout"])
        self.q("UPDATE db_version SET schema_family='hailstone-v1'")
        self.q("UPDATE schema_migrations SET state='stale'")
        with self.assertRaisesRegex(ValueError, "Unexpected migration history"):
            h.hs_baseline.verify(self.cur, plan["layout"])
        self.q("UPDATE schema_migrations SET state='applied'")
        self.assertFalse(h.hs_names.HISTORY & h.columns(self.cur, self.player).keys())
        self.assertEqual(self.q(f"SELECT id FROM {self.prefix}_content.faction_list"), ((99,),))
        self.assertIn("hs_process_events", h.table_info(self.cur, self.schemas["logs"]))
        self.assertFalse(h.event_index(self.cur, self.schemas["logs"], h.columns(self.cur, self.schemas["logs"])))
        self.assertNotIn("dynamic_zone_members", h.table_info(self.cur, self.player))
        self.assertIn("dynamic_zone_members", h.table_info(self.cur, self.schemas["runtime"]))
        verify = ("verify", "--manifest", str(self.out / "manifest.json"))
        subprocess.run([sys.executable, h.__file__, "verify", "--runtime", self.out, *verify[1:]],
                       stdout=subprocess.PIPE, check=True)
        self.q("SET SESSION TRANSACTION READ ONLY")
        self.invoke(*verify)
        self.q("SET SESSION TRANSACTION READ WRITE")
        # Even an updatable view with identical rows can route writes to the wrong table.
        for target in ("npc_types", "items"):
            self.q("ALTER ALGORITHM=MERGE SQL SECURITY INVOKER VIEW items AS "
                   f"SELECT * FROM {self.prefix}_content.{target}")
            if target != "items":
                with self.assertRaisesRegex(ValueError, "view definition changed"):
                    self.invoke(*verify)
        self.invoke(*verify)
        self.q("INSERT INTO dynamic_zone_members (id) VALUES (22)")
        self.assertEqual(self.q("SELECT id FROM saved_events ORDER BY id"), ((22,), (122,)))
        with self.assertRaisesRegex(ValueError, "mismatch"):
            self.invoke(*verify)
        with self.assertRaises(ValueError):
            self.invoke(*cmd)

    def test_physical_names_and_triggers(self):
        self.q("CREATE TABLE spells_new (id INT PRIMARY KEY, name VARCHAR(64))")
        self.q("INSERT INTO spells_new VALUES (80001,'Test spell')")
        self.q("CREATE TRIGGER spell_log AFTER INSERT ON spells_new FOR EACH ROW "
               "INSERT INTO saved_events VALUES (NEW.id)")
        self.q("CREATE TRIGGER character_log AFTER INSERT ON character_data FOR EACH ROW "
               "INSERT INTO saved_events VALUES (NEW.id)")
        self.q("CREATE TABLE character_consent (id INT PRIMARY KEY, "
               "FOREIGN KEY(id) REFERENCES character_data(id))")
        self.q("INSERT INTO character_consent VALUES (1)")
        layout = h.classify(h.table_info(self.cur, self.player))
        plan, records = h.audit(self.cur, self.schemas)
        review = h.review_template(records)
        for rec in review["triggers"]:
            rec["approved"] = True
            rec["replacement_body"] = rec["body"].replace("saved_events", self.player + ".saved_events")
        self.assertEqual({r["target_table"] for r in records if "target_table" in r}, {"characters", "spells"})
        self.q("ALTER TABLE faction_list ENGINE=InnoDB")
        manifest = h.split(self.cur, plan, self.runtime, review)
        h.verify(self.cur, manifest)
        self.assertEqual(manifest["layout"], layout)
        self.assertIn([self.player, "consent", self.player, "characters"], manifest["foreign_keys"])
        content = self.schemas["content"]
        self.assertIn("spells", h.table_info(self.cur, content))
        self.assertEqual(self.q("SELECT s.name FROM character_spells b JOIN spells_new s ON b.spell_id=s.id"),
                         (("Test spell",),))
        self.q("INSERT INTO character_data VALUES (2)")
        self.q(f"INSERT INTO {content}.spells_new VALUES (3,'Other')")
        self.q("REPLACE INTO spells_new VALUES (4,'Another')")
        self.q("UPDATE character_spells SET spell_id=4 WHERE id=7")
        self.assertEqual(self.q("SELECT id FROM saved_events ORDER BY id"), ((2,), (3,), (4,)))
        self.assertEqual(self.q(f"SELECT name FROM {content}.spells WHERE id=4"), (("Another",),))
        self.assertEqual(self.q("SELECT spell_id FROM spellbook"), ((4,),))
        self.q("DELETE FROM character_data WHERE id=2")
        self.assertEqual(self.q("SELECT id FROM characters"), ((1,),))

    def test_conflicting_name(self):
        self.q("CREATE VIEW spellbook AS SELECT id FROM character_spells")
        with self.assertRaisesRegex(ValueError, "occupied character.spellbook"):
            self.invoke("convert", "--prefix", self.prefix, "--offline-copy", self.player,
                        "--out", str(self.out), "--world", __file__)
        self.assertFalse(self.out.exists())
        self.assertIn("character_data", h.table_info(self.cur, self.player))

    def test_snapshot_comparisons(self):
        # Exercise both SQL strings used by the GM command, including other owners and timestamps.
        source = (h.ROOT / "zone/zonedb.cpp").read_text(encoding="utf-8")
        self.q("INSERT INTO inventory VALUES (7, 23, 102, 0),(7, 24, 103, 0),(8, 27, 107, 0)")
        self.q("INSERT INTO inventory_snapshots VALUES (10,7,23,105,0),(10,7,27,107,0),"
               "(11,7,24,103,0),(10,8,24,103,0)")
        for method, expected in (
            ("DivergeCharacterInvSnapshotFromInventory", ((23, 105), (27, 107))),
            ("DivergeCharacterInventoryFromInvSnapshot", ((23, 102), (24, 103))),
        ):
            body = source.split("ZoneDatabase::" + method + "(", 1)[1].split("StringFormat(", 1)[1]
            sql = "".join(re.findall(r'"([^"]*)"', body.split(");", 1)[0]))
            self.assertEqual(self.q(sql % (7, 10)), expected)
        self.q("CREATE INDEX other_name ON inventory_snapshots (charid)")
        self.assertFalse(h.snapshot_index(self.cur, self.player, h.columns(self.cur, self.player)))

    def test_migration_loses_inventory(self):
        self.q("DROP TRIGGER keep_member")
        self.q("DROP TRIGGER keep_member_two")

        def bad_import(*args, **kwargs):
            result = self.simulated_world(*args, **kwargs)
            if args[0][1] == "database:updates":
                self.q("DELETE FROM inventory")
            return result

        with mock.patch.object(h.subprocess, "run", side_effect=bad_import):
            with self.assertRaisesRegex(ValueError, "Protected row counts changed.*inventory"):
                self.invoke("convert", "--prefix", self.prefix, "--out", str(self.out),
                            "--offline-copy", self.player, "--world", __file__)
        self.assertFalse((self.out / "eqemu_config.json").exists())
        self.assertFalse(h.table_info(self.cur, self.schemas["content"]))

    def test_history_triggers_block_rebase(self):
        self.q("DROP TRIGGER keep_member")
        self.q("DROP TRIGGER keep_member_two")

        def hooked_import(*args, **kwargs):
            result = self.simulated_world(*args, **kwargs)
            if args[0][1] == "database:updates":
                self.q("CREATE TRIGGER history_hook BEFORE UPDATE ON db_version FOR EACH ROW "
                       "SET NEW.version = OLD.version")
            return result

        with mock.patch.object(h.subprocess, "run", side_effect=hooked_import):
            with self.assertRaisesRegex(ValueError, "Review triggers on version"):
                self.invoke("convert", "--prefix", self.prefix, "--out", str(self.out),
                            "--offline-copy", self.player, "--world", __file__)
        self.assertEqual(self.q("SELECT id FROM hs_deploys"), ((7,),))
        self.assertEqual(self.q("SELECT version FROM db_version"), ((9407,),))
        self.assertFalse((self.out / "eqemu_config.json").exists())

    def test_duplicate_index(self):
        self.q("CREATE TABLE spawn2 (id INT PRIMARY KEY, spawngroupID INT, KEY spawngroupID (spawngroupID), "
               "KEY spawn2_spawngroupid_idx (spawngroupID, id))")
        fields = h.columns(self.cur, self.player)
        def cleanup():
            return h.duplicate_spawn_index(self.cur, self.player, fields)
        self.assertFalse(cleanup())
        self.q("ALTER TABLE spawn2 DROP INDEX spawn2_spawngroupid_idx, ADD KEY spawn2_spawngroupid_idx (spawngroupID)")
        self.q("CREATE TABLE spawn_ref (gid INT, FOREIGN KEY(gid) REFERENCES spawn2(spawngroupID))")
        self.assertFalse(cleanup())
        self.q("DROP TABLE spawn_ref")
        sql, = cleanup()
        self.q(sql)
        self.assertFalse(cleanup())
        self.assertEqual({r[2] for r in self.q("SHOW INDEX FROM spawn2")}, {"PRIMARY", "spawngroupID"})

    def test_active_deploy_blocks_rebase(self):
        self.q("CREATE TABLE hs_deploys (active INT)")
        self.q("INSERT INTO hs_deploys VALUES (1)")
        plan, _ = h.audit(self.cur, self.schemas)
        self.assertIn("Resolve active deployments before converting", plan["blockers"])
        self.assertEqual(self.q("SELECT active FROM hs_deploys"), ((1,),))

    def test_migration_guards(self):
        self.q("UPDATE db_version SET custom_version=1")
        plan, _ = h.audit(self.cur, self.schemas)
        self.assertIn("Missing applied migrations", plan["blockers"][0])
        self.q("DROP TABLE hs_migrations_applied")
        plan, _ = h.audit(self.cur, self.schemas)
        self.assertIn("without a Hailstone", plan["blockers"][0])
        with self.assertRaisesRegex(ValueError, "versions differ"):
            with mock.patch.object(h.subprocess, "run", return_value=mock.Mock(
                    stdout='{"database_version": 42, "custom_database_version": 1}')):
                h.native(Path(__file__), self.runtime, self.cfg["server"]["database"], "database:version")

    def test_safety(self):
        self.q("INSERT INTO trader(id, item_unique_id) VALUES (4, 'legacy-id')")
        self.q(f"CREATE DATABASE {self.prefix}_content")
        self.q("ALTER TABLE hs_quest_rule ADD FOREIGN KEY (id) REFERENCES account(id)")
        plan = json.loads(json.dumps(h.audit(self.cur, self.schemas)[0]))
        self.assertEqual(len(plan["blockers"]), 3)
        with self.assertRaisesRegex(ValueError, "offline-copy"):
            self.invoke("convert", "--prefix", self.prefix, "--out", str(self.out), "--offline-copy", "wrong")
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
