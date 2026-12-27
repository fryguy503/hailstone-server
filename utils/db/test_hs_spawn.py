"""Synthetic spawn schedule and shared task SQL coverage. No game connections."""
import json
import os
from pathlib import Path
import re
import unittest
from uuid import uuid4

import hs_spawn

ROOT = Path(__file__).resolve().parents[2]


def native_query(path, start):
    # Exercise the native statements, including how they name physical tables.
    source = (ROOT / path).read_text(encoding="utf-8")
    begin = source.index('"' + start)
    literals = re.match(r'(?:"[^"\n]*"\s*)+', source[begin:])
    return "".join(re.findall(r'"([^"\n]+)"', literals[0]))


class NamesTest(unittest.TestCase):
    def test_runtime_projection_and_insert_match(self):
        path = "common/repositories/spawn_event_schedules_repository.h"
        fields = "event_id, " + ", ".join(hs_spawn.FIELDS)
        self.assertIn("SELECT " + fields + " FROM spawn_event_schedules", native_query(path, "SELECT event_id"))
        save = native_query(path, "INSERT INTO spawn_event_schedules")
        self.assertIn("(" + fields + ") VALUES", save)
        self.assertNotIn("UPDATE spawn_events ", save)


@unittest.skipUnless(os.getenv("HS_LAYOUT_TEST_CONNECTION"), "requires disposable loopback MariaDB")
class SpawnScheduleTest(unittest.TestCase):
    def setUp(self):
        import pymysql
        opts = json.loads(Path(os.environ["HS_LAYOUT_TEST_CONNECTION"]).read_text(encoding="utf-8-sig"))
        self.assertEqual(opts["host"], "127.0.0.1")
        self.assertNotIn("database", opts)
        conn = pymysql.connect(**opts, autocommit=True, charset="utf8mb4", connect_timeout=5)
        self.addCleanup(conn.close)
        self.cur = conn.cursor()
        self.db = "hs_test_" + uuid4().hex
        self.sql(f"CREATE DATABASE {self.db} DEFAULT CHARACTER SET utf8mb4")
        self.addCleanup(self.sql, f"DROP DATABASE {self.db}")
        self.sql(f"USE {self.db}")
        self.sql("SET SESSION sql_mode='STRICT_ALL_TABLES'")

    def sql(self, text):
        self.cur.execute(text)
        return self.cur.fetchall()

    def events(self):
        self.sql("""CREATE TABLE spawn_events (
            id INT UNSIGNED PRIMARY KEY, zone VARCHAR(16), cond_id INT, period INT,
            next_minute INT, next_hour INT, next_day INT, next_month INT, next_year INT,
            enabled INT, strict INT, name VARCHAR(32)
        ) ENGINE=InnoDB""")
        self.sql("""INSERT INTO spawn_events VALUES
            (1, 'alpha', 7, 30, 5, 23, 17, 9, 3400, 0, 1, 'Disabled'),
            (2, 'beta', 8, 20, 0, 0, 0, 0, 0, 1, 0, 'Reset')""")

    def test_seed_and_runtime_writes(self):
        hs_spawn.prepare(self.cur, self.db)  # Optional absent table
        self.events()
        before = self.sql("SELECT * FROM spawn_events ORDER BY id")
        hs_spawn.prepare(self.cur, self.db)
        hs_spawn.prepare(self.cur, self.db)
        path = "common/repositories/spawn_event_schedules_repository.h"
        load = native_query(path, "SELECT event_id").format("1,2")
        self.assertEqual(sorted(self.sql(load)), [r[:-1] for r in before])
        self.sql("DELETE FROM spawn_event_schedules WHERE event_id=2")
        save = native_query(path, "INSERT INTO spawn_event_schedules")
        for row in before:
            self.sql(save.format(*row[:4], 45, 8, 1, 2, 3401, 1, 0))
        self.assertEqual(sorted(self.sql(load)), [(*r[:4], 45, 8, 1, 2, 3401, 1, 0) for r in before])
        self.assertEqual(self.sql("SELECT * FROM spawn_events ORDER BY id"), before)
        with self.assertRaisesRegex(ValueError, "differ"):
            hs_spawn.prepare(self.cur, self.db)

    def test_collision_refused(self):
        self.events()
        self.sql("CREATE TABLE spawn_event_schedules (id INT PRIMARY KEY)")
        with self.assertRaisesRegex(ValueError, "unknown layout"):
            hs_spawn.prepare(self.cur, self.db)
        with self.assertRaisesRegex(ValueError, "selected offline"):
            hs_spawn.prepare(self.cur, "other")

    def test_shared_task_member_names(self):
        query = native_query("world/shared_task_manager.cpp", "SELECT m.shared_task_id, m.character_id, m.is_leader")
        self.sql("CREATE TABLE characters (id INT PRIMARY KEY, name VARCHAR(32))")
        self.sql("INSERT INTO characters VALUES (1, 'One')")
        self.sql("CREATE TABLE shared_task_members (shared_task_id BIGINT, character_id INT, is_leader INT)")
        self.sql("INSERT INTO shared_task_members VALUES (7,1,1),(7,2,0),(4294967303,1,0)")
        self.assertEqual(sorted(self.sql(query)), [(7, 1, 1, "One"), (7, 2, 0, None), (4294967303, 1, 0, "One")])


if __name__ == "__main__":
    unittest.main()
