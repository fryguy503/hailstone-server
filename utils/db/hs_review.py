"""Conservative review of installed base tables. No query reads a gameplay row."""
from collections import defaultdict
import csv
import hs_names
import os
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
REPO = re.compile(r"\b(?:Base)?([A-Z]\w*Repository)::")
SQL = re.compile(r"\b(?:FROM|JOIN|INTO|UPDATE|TABLE)\s+`?([a-z_][a-z0-9_]*)\b", re.I)
AA = {"aa_ability", "aa_ranks", "aa_rank_effects", "aa_rank_prereqs", "character_alternate_abilities"}
LEGACY = {"aa_actions", "aa_effects", "altadv_vars", "character_alternate_abilities_old",
          "bugs", "launcher", "launcher_zones", "perl_event_export_settings", "qs_player_aa_purchase_log",
          "character_inventory", "character_keyring", "character_timers", "character_zone_flags",
          "character_faction_values", "character_data_legacy", "parcels", "character_lookup"}
DEFINITIONS = {"achievement_rewards", "achievement_reward_options", "achievement_reward_option_entries",
               "achievement_reward_sets", "achievement_cast_restrictions", "achievement_component_counts",
               "task_rewards", "task_reward_options", "task_reward_option_entries", "task_reward_sets"}
SPECIAL = {
    **{t: "Clear offline after historical import. See legacy-control.json" for t in hs_names.HISTORY},
    "inventory_snapshots": "Keep separate from inventory. Check character-first history index",
    "spells_new": "Keep Content definitions separate from spellbook",
    "character_spells": "Keep earned spell IDs separate from Content",
    "character_parcels": "Keep deliveries distinct from legacy parcels",
    "qs_player_aa_rate_hourly": "Keep conditional QueryServ increments and unique hourly key",
    "trader_audit": "Keep conditional Bazaar history",
    "spawn_events": "Keep authored events in Content. Seed runtime schedules",
    "player_event_logs": "Keep history separate from rollups. Check character timeline index",
    "character_data": "Keep identity and durable state. Profile frequent updates before splitting",
}


def native_evidence(layout, headers=None):
    """Find likely consumers outside generated code. Dynamic SQL and external clients need review."""
    old_names = {physical: old for old, physical in hs_names.registry().items()}
    repos = {}
    for path in (ROOT / "common/repositories/base").glob("base_*_repository.h"):
        body = path.read_text(encoding="utf-8")
        cls = re.search(r"\bclass Base(\w+Repository)\b", body)
        name = re.search(r'TableName\(\)\s*\{\s*return std::string\("([a-z0-9_]+)"\);', body)
        if cls and name:
            repos[cls[1]] = name[1]
            if headers is not None:
                headers[name[1]] = path.name
    hits = defaultdict(set)
    for directory in ("common", "world", "zone", "hs-control", "ucs", "loginserver", "queryserv", "shared_memory"):
        for path in (ROOT / directory).rglob("*"):
            if (path.suffix not in (".cpp", ".h", ".hpp") or "repositories" in path.parts or
                    path.name.startswith("database_update_manifest") or path.name == "database_schema.h"):
                continue
            body = path.read_text(encoding="utf-8", errors="replace")
            found = {repos.get(c) for c in REPO.findall(body)}
            found.update(t.lower() for t in SQL.findall(body))
            for t in {old_names.get(name, name) for name in found}.intersection(layout.keys()):
                hits[t].add(path.relative_to(ROOT).as_posix())
    return hits


def recommendation(table, hits):
    if table in SPECIAL:
        return SPECIAL[table]
    if table in AA:
        return "Keep separate AA keys and cardinalities. See AA review"
    if table in LEGACY or "__pre_" in table or "_backup_" in table or table.startswith("__pr"):
        return "Legacy or backup candidate. Verify external access and reconcile before archiving"
    if table in DEFINITIONS:
        return "Compare to normalized reward and achievement definitions before moving to Content"
    if table.startswith("spire_"):
        return "Preserve Spire dependency. Test with installed Spire version"
    if table.startswith("shared_task"):
        return "Keep active children separate. Group by task during recovery"
    if table.startswith("qs_"):
        return "Review QueryServ rules and historic retention"
    if hits:
        return "Keep pending workload review"
    return "Inspect dynamic SQL, scripts, tools and extensions before changing"


def index_review(indexes):
    """Only flag non-unique BTREE indexes. A wider alternate key may cost more to read."""
    notes = set()
    for key, (nonunique, cols) in indexes.items():
        if not nonunique:
            continue
        for other, (ordinary, wider) in indexes.items():
            if key == other or cols != wider[:len(cols)]:
                continue
            if len(cols) == len(wider) and ordinary and key < other:
                continue
            kind = "same columns as" if len(cols) == len(wider) else "prefix of"
            notes.add(f"{key} {kind} {other}")
    return " | ".join(sorted(notes))


def metadata(cur, db):
    cur.execute("""SELECT TABLE_NAME, TABLE_ROWS, DATA_LENGTH + INDEX_LENGTH
                   FROM information_schema.TABLES WHERE TABLE_SCHEMA=%s AND TABLE_TYPE='BASE TABLE'""", (db,))
    sizes = {t: (n, b) for t, n, b in cur.fetchall()}
    cur.execute("""SELECT TABLE_NAME, INDEX_NAME, NON_UNIQUE, COLUMN_NAME, SUB_PART, COLLATION
                   FROM information_schema.STATISTICS WHERE TABLE_SCHEMA=%s AND INDEX_TYPE='BTREE'
                   ORDER BY TABLE_NAME, INDEX_NAME, SEQ_IN_INDEX""", (db,))
    indexes = defaultdict(dict)
    for t, key, flag, col, part, order in cur.fetchall():
        indexes[t].setdefault(key, (flag, []))[1].append((col, part, order))
    return sizes, indexes


def write_report(path, plan, sizes, indexes):
    headers = {}
    hits = native_evidence(plan["layout"], headers)
    with open(path, "x", encoding="utf-8", newline="", opener=lambda p, flags: os.open(p, flags, 0o600)) as f:
        writer = csv.writer(f, delimiter="\t", lineterminator="\n")
        writer.writerow(["Source", "Schema role", "Base table", "Estimated rows", "Allocated MiB",
                         "Likely native files", "Example sources", "Recommendation", "Index review", "Generated base"])
        for t, role in sorted(plan["layout"].items()):
            n, b = sizes[t]
            notes = index_review(indexes.get(t, {}))
            if notes.lstrip().startswith(("=", "+", "-", "@")):
                notes = "'" + notes
            target = plan["renames"].get(t, t)
            if t in plan.get("export_reward_maps", ()):
                role, target = "offline", "legacy-reward-maps.json"
            writer.writerow([t, role, target, n, round(b / 1048576, 2) if b is not None else "",
                             len(hits[t]), " | ".join(sorted(hits[t])[:3]), recommendation(t, hits[t]), notes, headers.get(target, "")])
