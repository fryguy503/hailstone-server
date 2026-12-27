"""Offline trigger review, drift detection and restore tests."""

import importlib.util
import json
from pathlib import Path
import re
from types import SimpleNamespace
import unittest

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("hs_layout_triggers", ROOT / "utils/db/hs_layout_triggers.py")
triggers = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(triggers)


def record(**changes):
    return {
        "schema": "stage", "table": "items", "name": "annotate", "timing": "BEFORE",
        "event": "INSERT", "action_order": 1, "body": "SET NEW.name='old'", "sql_mode": "ANSI_QUOTES",
        "charset": "utf8mb4", "collation": "utf8mb4_bin", "database_collation": "utf8mb4_unicode_ci",
        "definer": "dev@localhost", "target": "content", **changes,
    }


class Cursor:
    session = ("STRICT_ALL_TABLES", "utf8mb4", "utf8mb4_general_ci")

    def __init__(self, *records):
        self.connection = SimpleNamespace(client_flag=0)
        self.records = records
        self.calls = []
        self.fail = False

    def execute(self, sql, args=None):
        self.calls.append((sql, args))
        if sql.startswith(triggers._QUERY):
            self.schema = args[0]
            self.tables = args[1] if len(args) == 2 else None
        elif self.fail and sql.startswith("CREATE"):
            raise ValueError("Sensitive literal from the server")

    def fetchall(self):
        return [tuple(r[k] for k in triggers._FIELDS) for r in self.records
                if r["schema"] == self.schema and (self.tables is None or r["table"] in self.tables)]

    def fetchone(self):
        return self.session


class TriggerReviewTest(unittest.TestCase):
    def setUp(self):
        self.records = [record(), record(name="after_first", action_order=2)]
        self.review = json.loads(json.dumps(triggers.review_template(self.records)))
        for item in self.review["triggers"]:
            item["approved"] = True

    def test_metadata_limited_to_moving_tables_sorted_by_action_order(self):
        cursor = Cursor(*reversed(self.records), record(table="pets"), record(table="unused"))
        result = triggers.load_triggers(cursor, "stage", {"items": "content", "pets": "stage"})
        self.assertEqual(result, self.records)
        self.assertEqual(cursor.tables, ("items",))
        self.assertTrue(all(sql.lstrip().startswith("SELECT") for sql, args in cursor.calls))
        for value in (record(body=None), record(definer=None), record(event="OTHER")):
            with self.assertRaises(ValueError):
                triggers.load_triggers(Cursor(value), "stage", {"items": "content"})

    def test_missing_duplicate_or_incomplete_approvals_block(self):
        for review in [None, {}, {"format": 1, "triggers": []}, triggers.review_template(self.records),
                       {"format": 1, "triggers": self.review["triggers"] * 2}]:
            with self.subTest(review=review), self.assertRaises(ValueError):
                triggers.validate_triggers(self.records, review)
        for key, bad in [("approved", 1), ("approved", "true"), ("fingerprint", "incorrect"),
                         ("body", "changed"), ("replacement_body", " "), ("replacement_body", "\0")]:
            review = json.loads(json.dumps(self.review))
            review["triggers"][0][key] = bad
            with self.subTest(key=key), self.assertRaises(ValueError):
                triggers.validate_triggers(self.records, review)

    def test_new_body_destination_or_definer_invalidates_approval(self):
        for change in [dict(target="other"), dict(body="SET NEW.name='changed'"), dict(definer="other@localhost")]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                triggers.validate_triggers([record(**change), self.records[1]], self.review)
        triggers.validate_triggers(self.records[::-1], self.review)

    def test_recheck_before_dropping_anything(self):
        cursor = Cursor(*self.records, record(name="new", action_order=3))
        with self.assertRaisesRegex(ValueError, "changed"):
            triggers.detach_triggers(cursor, self.records)
        self.assertEqual(len(cursor.calls), 1)
        cursor = Cursor(*self.records)
        triggers.detach_triggers(cursor, self.records)
        self.assertEqual([sql for sql, _ in cursor.calls[1:]],
                         ["DROP TRIGGER `stage`.`annotate`", "DROP TRIGGER `stage`.`after_first`"])

    def test_attach_uses_reviewed_body_definer_and_order_then_restores_session(self):
        body = "BEGIN SET NEW.name='reviewed'; SET NEW.id=1; END"
        self.review["triggers"][0]["replacement_body"] = body
        cursor = Cursor(record(schema="content", body=body), {**self.records[1], "schema": "content"})
        triggers.attach_triggers(cursor, self.records[::-1], self.review)
        self.assertEqual(cursor.calls[1], (triggers._SET_SESSION, ("ANSI_QUOTES", "utf8mb4", "utf8mb4_bin")))
        self.assertEqual(cursor.calls[2][0], "CREATE DEFINER=`dev`@`localhost` TRIGGER `content`.`annotate` "
                         "BEFORE INSERT ON `content`.`items` FOR EACH ROW " + body)
        self.assertIn("`after_first`", cursor.calls[4][0])
        self.assertEqual(cursor.calls[5], (triggers._SET_SESSION, cursor.session))

    def test_no_client_multi_statements_or_leaked_server_diagnostics(self):
        cursor = Cursor()
        cursor.connection.client_flag = 1 << 16
        with self.assertRaises(ValueError):
            triggers.attach_triggers(cursor, self.records, self.review)
        self.assertFalse(cursor.calls)
        cursor.connection.client_flag = 0
        cursor.fail = True
        with self.assertRaises(ValueError) as error:
            triggers.attach_triggers(cursor, self.records, self.review)
        self.assertNotIn("Sensitive literal", str(error.exception))
        self.assertEqual(cursor.calls[-1], (triggers._SET_SESSION, cursor.session))

    def test_verify_detects_metadata_drift(self):
        cursor = Cursor(record(schema="content", action_order=2), {**self.records[1], "schema": "content", "action_order": 1})
        with self.assertRaisesRegex(ValueError, "order"):
            triggers.attach_triggers(cursor, self.records, self.review)

    def test_non_ascii_uses_defining_charset_and_quotes_identifiers(self):
        sql = triggers._create_sql(record(name="set`name", definer="acct@dev@localhost", charset="latin1"),
                                   "SET NEW.name='café'")
        self.assertIn(b"`acct@dev`@`localhost`", sql)
        self.assertIn(b"`set``name`", sql)
        self.assertIn(b"caf\xe9", sql)
        with self.assertRaises(ValueError):
            triggers._create_sql(record(charset="latin1"), "SET NEW.name='漢'")

    def test_no_triggers_no_review_or_sql(self):
        cursor = Cursor()
        self.assertEqual(triggers.load_triggers(cursor, "stage", {}), [])
        triggers.validate_triggers([], None)
        triggers.detach_triggers(cursor, [])
        triggers.attach_triggers(cursor, [], None)
        self.assertFalse(cursor.calls)

    def test_receipt_is_stable_private_and_sensitive_to_trigger_changes(self):
        records = [record(schema="content"), record(schema="stage", table="inventory")]
        baseline = triggers.trigger_receipt(Cursor(*records), ["stage", "content"])
        self.assertEqual(len(baseline), 2)
        self.assertTrue(all(re.fullmatch("[0-9a-f]{64}", value) for value in baseline))
        self.assertEqual(baseline, triggers.trigger_receipt(Cursor(*records[::-1]), ["content", "stage"]))
        records[0]["body"] = "SET NEW.name='changed'"
        self.assertNotEqual(baseline, triggers.trigger_receipt(Cursor(*records), ["stage", "content"]))
        self.assertNotEqual(baseline, triggers.trigger_receipt(Cursor(records[1]), ["stage", "content"]))


if __name__ == "__main__":
    unittest.main()
