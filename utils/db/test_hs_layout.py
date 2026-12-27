"""Offline unit tests and optional MariaDB rehearsal of the four-schema converter."""
import contextlib
import io
import json
import os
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

    def test_schema_guards(self):
        for db, prefix in [("x_runtime", "x"), ("x_CONTENT", "x"), ("mysql", "x"),
                           ("db", "a" * 60), ("db", "x.y"), ("db", ""), ("db", "db`")]:
            with self.assertRaises(ValueError):
                h.names(db, prefix)
        with self.assertRaises(ValueError):
            h.classify(["Items"])
        with self.assertRaises(ValueError):
            h.check_unsplit({"server": {"database": {}}}, {"database": {"logs_schema": "old"}})

    def test_config_preserves_existing_values(self):
        source = {"server": {"database": {"host": "localhost", "db": "player", "port": 3306}},
                  "spire": {"launcher_start": True}}
        cfg, hs = h.config_for(source, {"testing": {}}, h.names("player", "new"))
        self.assertNotIn("content_database", source["server"])
        self.assertEqual(cfg["server"]["content_database"]["db"], "new_content")
        self.assertFalse(cfg["spire"]["launcher_start"])
        self.assertFalse(hs["database"]["migrate_at_boot"])
        self.assertEqual(hs["database"]["runtime_schema"], "new_runtime")
        self.assertEqual(hs["database"]["logs_schema"], "new_logs")
        self.assertIn("testing", hs)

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
            h.run(self.cur, args, self.cfg, {})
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
        self.assertEqual(args[0][2:], ["--phase", "all", "--skip-backup"])
        version = h.target_versions()[1]
        self.q(f"UPDATE db_version SET custom_version={version}")
        for n in range(1, version + 1):
            self.q(f"INSERT INTO hs_migrations_applied VALUES ('custom',{n},'applied')")
        self.q("CREATE TABLE hs_process_events (id INT PRIMARY KEY)")
        # Complete stub tables only, never fill fields the bridge should repair.
        _, gaps = h.repository_gaps(h.columns(self.cur, self.player))
        for t, fields in gaps.items():
            for field in fields:
                self.assertNotIn(field, ("guid", "evolve_amount", "initialduration", "bucket_comparison", "item_sn"))
                self.q(f"ALTER TABLE {h.ident(t)} ADD {h.ident(field)} INT DEFAULT NULL")

    def test_conversion(self):
        plan = json.loads(self.invoke("plan", "--prefix", self.prefix, "--export-triggers", str(self.review)))
        self.assertEqual(plan["triggers_requiring_review"], 2)
        self.assertGreater(len(plan["repairs"]), 5)
        self.assertIn("faction_list", plan["myisam"])
        self.assertEqual(plan["blockers"], [])
        self.assertEqual(len(plan["indexes"]), 1)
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
        self.assertEqual(self.q("SELECT initialduration FROM character_buffs"), ((22,),))
        self.assertEqual(self.q("SELECT InitialDuration FROM merc_buffs"), ((45,),))
        self.assertEqual(self.q("SELECT character_id, slot_id, caster_name, melee_rune, initialduration "
                                "FROM character_pet_buffs"), ((7, 2, "Caster", 77, 13),))
        self.assertEqual(self.q("SELECT spell_id, LENGTH(bucket_value) FROM spell_buckets"), ((12, 200),))
        self.assertEqual(self.q("SELECT version FROM db_version"), ((9407,),))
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
