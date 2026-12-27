"""Offline regression checks for v1 table placement and full-row repository keys."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
GENERATORS = ROOT / "utils/scripts/generators"
sys.path.insert(0, str(GENERATORS))
import repository_schema as repo


def sample(physical, columns, key):
    return {"columns": [
        [name, physical, "varchar" if name == "label" else "int",
         "varchar(100)" if name == "label" else "int unsigned", n, "PRI" if name in key else "",
         "''" if name == "label" else "0", "auto_increment" if name == "id" and len(key) == 1 else ""]
        for n, name in enumerate(columns, 1)
    ], "key": key}


class RepositoryTest(unittest.TestCase):
    def test_names(self):
        mapping = repo.hs_names.registry()
        headers = repo.repository_headers()
        self.assertIn("character_data", headers)
        self.assertIn("spells_new", headers)
        for source, text in headers.items():
            name = re.search(r'TableName\(\)\s*\{\s*return std::string\("(\w+)"\);', text)
            self.assertIsNotNone(name, source)
            self.assertEqual(name[1], mapping.get(source, source))

    def test_all_schema_roles(self):
        data = {"character": {"characters": sample("characters", ["id"], ["id"])},
                "content": {"spells": sample("spells", ["id"], ["id"])},
                "logs": {"player_event_logs": sample("player_event_logs", ["id"], ["id"])},
                "runtime": {"respawn_times": sample("respawn_times", ["id", "instance_id"], ["id", "instance_id"])}}
        for role, table, source in (
            ("character", "characters", "character_data"), ("content", "spells", "spells_new"),
            ("runtime", "respawn_times", "respawn_times"), ("logs", "player_event_logs", "player_event_logs"),
        ):
            for query in {source, table}:
                tasks, gaps = repo.plan(data, {}, query)
                self.assertEqual(gaps, {})
                self.assertEqual(tasks[source]["physical"], table)
                self.assertEqual(tasks[source]["role"], role)
        data["character"]["spells_new"] = data["content"].pop("spells")
        self.assertIn("spells_new", repo.plan(data, {}, "spells_new")[1])

    def test_physical_name_generation(self):
        for source, physical, role in (
            ("merchantlist", "merchant_stock", "content"),
            ("merchantlist_temp", "merchant_resale_stock", "runtime"),
            ("sharedbank", "shared_bank", "character"),
            ("object_contents", "world_container_items", "character"),
            ("merc_inventory", "merc_equipment_templates", "content"),
        ):
            data = {role: {physical: sample(physical, ["id"], ["id"])}}
            for table in (source, physical):
                tasks, gaps = repo.plan(data, {}, table)
                self.assertFalse(gaps)
                self.assertEqual(tasks[source]["role"], role)
                self.assertEqual(tasks[source]["physical"], physical)

    def test_projection_safety(self):
        headers = {"character_data": 'Columns() { return {"id"}; }'}
        table = sample("characters", ["id", "extra"], ["id"])
        data = {"character": {"characters": table}}
        self.assertIn("projected columns", repo.plan(data, headers, "all")[1]["character_data"])
        table["key"] = []
        self.assertIn("no complete", repo.plan(data, headers, "all")[1]["character_data"])
        with self.assertRaises(ValueError):
            repo.plan(data, {}, "../characters")

    def test_rejects_key_drift(self):
        headers = {"character_skills": repo.repository_headers()["character_skills"]}
        table = sample("skills", ["id", "skill_id", "value"], ["id"])
        data = {"character": {"skills": table}}
        self.assertIn("repository key differs", repo.plan(data, headers, "all")[1]["character_skills"])
        table["key"] = ["id", "skill_id"]
        self.assertIn("character_skills", repo.plan(data, headers, "all")[0])

    def test_whole_key(self):
        self.assertEqual(repo.choose_key([
            ("PRIMARY", "id", "NO", None), ("PRIMARY", "slot", "NO", None),
            ("alternate", "serial", "NO", None)
        ]), ["id", "slot"])
        self.assertEqual(repo.choose_key([
            ("unique", "owner", "NO", None), ("unique", "type", "NO", None)
        ]), ["owner", "type"])
        self.assertEqual(repo.choose_key([("prefix", "field", "NO", 8), ("nullable", "field", "YES", None)]), [])

    def test_generated_key_types(self):
        headers = repo.repository_headers()
        self.assertIn("Strings::Escape(key.name)", headers["launcher"])
        for table, text in headers.items():
            self.assertNotIn("database.QueryDatabase(", text)
            primary = re.search(r'PrimaryKey\(\)\s*\{\s*return std::string\("(\w+)"\);', text)
            if primary and re.search(r'\bu?int64_t\s+' + primary[1] + r';', text):
                self.assertNotRegex(text, r'\bint ' + table + r'_id\b')

    def test_scoped_modifications(self):
        headers = repo.repository_headers()
        for table, keys in {
            "inventory": ["character_id", "slot_id"], "character_alternate_abilities": ["id", "aa_id"],
            "aa_rank_effects": ["rank_id", "slot"], "aa_rank_prereqs": ["rank_id", "aa_id"],
            "character_pet_buffs": ["character_id", "pet", "slot_id"],
            "character_skills": ["id", "skill_id"], "inventory_snapshots": ["time_index", "charid", "slotid"],
            "instance_list_player": ["charid", "id"], "account_flags": ["p_accid", "p_flag"],
            "bot_blocked_buffs": ["bot_id", "spell_id"],
        }.items():
            text = headers[table]
            clause = text.split("KeyFilter(", 1)[1].split(";", 1)[0]
            self.assertEqual(re.findall(r"`(\w+)` =", clause), keys, table)
            self.assertIn("DeleteWhere(db, KeyFilter(key))", text)
            self.assertNotIn("PrimaryKey()", text)
            self.assertNotIn("LastInsertedID()", text)
            if "static int UpdateOne(" in text:
                self.assertIn("KeyFilter(e)", text)
        self.assertIn("Strings::Escape(key.p_flag)", headers["account_flags"])

    @unittest.skipUnless(shutil.which("perl"), "requires Perl")
    def test_generate_from_synthetic_catalog(self):
        tasks = {
            "character_data": dict(sample("characters", ["id", "label"], ["id"]), physical="characters", role="character"),
            "character_skills": dict(sample("skills", ["id", "slot", "value"], ["id", "slot"]),
                                     physical="skills", role="character"),
            "account_flags": dict(sample("account_flags", ["id", "label"], ["id", "label"]),
                                  physical="account_flags", role="character"),
        }
        tasks["character_data"]["columns"][0][2:4] = ["bigint", "bigint unsigned"]
        with tempfile.TemporaryDirectory() as root:
            base = Path(root) / "common/repositories/base"
            base.mkdir(parents=True)
            shutil.copytree(ROOT / "common/repositories/template", base.parent / "template")
            shutil.copy(GENERATORS / "repository-generator.pl", root)
            (Path(root) / "repository_schema.py").write_text("print(" + repr(json.dumps(tasks)) + ")", encoding="utf-8")
            result = subprocess.run(["perl", "repository-generator.pl", "offline", "all", "base"],
                                    cwd=root, env=dict(os.environ, PYTHON=sys.executable), capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            generated = {name: (base / f"base_{name}_repository.h").read_text(encoding="utf-8") for name in tasks}
            for text in generated.values():
                self.assertFalse([line for line in text.splitlines() if "{{" in line])
            self.assertIn('return std::string("characters")', generated["character_data"])
            self.assertIn("results.LastInsertedID()", generated["character_data"])
            self.assertIn("uint64_t character_data_id", generated["character_data"])
            self.assertIn("`id` = {} AND `slot` = {}", generated["character_skills"])
            self.assertIn("KeyFilter(e)", generated["character_skills"])
            self.assertNotIn("results.LastInsertedID()", generated["character_skills"])
            self.assertIn("Strings::Escape(key.label)", generated["account_flags"])
            self.assertNotIn("static int UpdateOne(", generated["account_flags"])


if __name__ == "__main__":
    unittest.main()
