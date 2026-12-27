# Table ownership and performance review

This review uses the names from the imported schema so operators can find the original
queries. The [conversion runbook](database-conversion.md) covers the physical move.
Recommendations below require a rehearsal on a restore. No table is dropped on the
strength of a source search. See the [AA review](aa-table-review.md) for rank storage
and the `--table-report` option for an inventory of the specific restore.

## First priorities

1. **Protect inventory restores.** The [GM command](../../zone/gm_commands/invsnapshot.cpp)
   compares slots and item IDs only. It cannot prove equality of charges, augments or
   GUIDs. [Restore](../../common/database/character_maintenance.h) locks the active
   character and account, validates the holder and token when leases are enforced,
   locks the snapshot and inventory, saves the old inventory and checks all affected
   row counts in a single transaction. It refuses duplicate nonzero GUIDs in the
   snapshot or conflicts with other inventories or the shared bank. Review transfers
   first. The checks cannot trace zero GUIDs or assets moved to other storage such as
   mail or corpses. After an unconfirmed commit, inspect the database before retrying.
2. **Keep live inventory and snapshots separate in Character.** The legacy primary
   key starts with `time_index`, useful for [global expiry](../../common/database.cpp).
   The converter targets `(charid, time_index, slotid)` after column normalization
   for per-character list, comparison and cleanup. Check `EXPLAIN` for
   `ListCharacterInvSnapshots` and measure snapshot insertion cost too. A shorter
   secondary key may already supply this order through InnoDB's primary key suffix.
3. **Shared-task recovery.** [LoadSharedTaskState](../../world/shared_task_manager.cpp)
   groups members, activities and dynamic-zone links by task once and loads character names
   with the membership query. Completed history stays separate. Compare cold boot duration,
   peak memory and restored memberships on a populated restore.
4. **Redundant indexes.** On the offline restore the converter removes only
   `spawn2_spawngroupid_idx` when both known `spawn2(spawngroupID)` indexes are ordinary,
   active, ascending, nonunique, full-column BTREE indexes without comments or foreign key
   dependencies. Check custom query hints before conversion. To recreate the removed index
   on the Content connection, run `CREATE INDEX spawn2_spawngroupid_idx ON spawn2 (spawngroupID)`.
   Keep the secondary indexes on `account_kill_counts(account_id)` and `skills(id)` until
   workload measurements justify removal.

## Character ownership and administrative copies

The converter moves entire base tables. The [server maintenance operations](../../common/database.cpp)
use a narrower policy. Changes require transactional base tables. The server checks
table engines in each configured schema before writing.

- A deletion requires an active character with a known account and ID. The final
  update or delete matches both IDs and must affect exactly one row. A hard delete
  refuses a guild leader until leadership is transferred or the guild disbanded.
- The [ownership list](../../common/database_schema.h) uses `corpses.charid`,
  `pet_buffs.character_id` and `instance_list_player.charid`. Hard deletion
  removes corpse items by `corpse_id` and parcel contents by `parcels_id` through
  their owning parents. Unrelated child IDs and guild IDs never identify a character.
- Copy creates a fresh ID, name, account assignment and birthday. It preserves
  appearance, class, deity, race, base attributes, regular level and experience,
  experience enablement, hunger, thirst and location outside the original instance.
  The new character starts with one HP. The only child records copied are learned
  recipes, binds without instances, disciplines, languages, skills, memorized spells
  and spellbook entries. A shrouded source or ambiguous destination account is refused.
- GM privileges, mail keys, guild membership, currencies, inventory, parcels, corpses,
  snapshots, alternate advancement ranks, points and experience, leadership, PvP
  rewards and pending claims stay with the original character.

Run the [maintenance tests](../../tests/character_maintenance_test.h) and rehearse
with two owners, overlapping unrelated IDs and multiple children on a disposable
restore. Verify rollback on failed insert or delete and inspect both owners after
an interrupted commit.

## Snapshot history measurement

One local test used disposable MariaDB containers with tmpfs storage, 32 visible logical
CPUs on a Ryzen 9 7950X and a single PyMySQL connection over loopback. The fixture held
200,000 synthetic rows, comprising 200 owners, 100 timestamps and 10 slots per snapshot.
After `ANALYZE TABLE` and one warm-up, ten consecutive history queries returned identical
groups before and after indexing. No errors, disconnects or failed comparisons occurred.

| MariaDB | Primary index scan, ten reads | Character-first index, ten reads |
|---|---:|---:|
| 10.5.4 | 210.9 ms | 8.2 ms |
| 10.11.6 | 177.7 ms | 7.8 ms |

```sql
SELECT time_index, COUNT(*) FROM inventory_snapshots
WHERE charid = 42 GROUP BY time_index ORDER BY time_index DESC;
```

Both plans changed from a full index scan to a lookup estimated at 1,000 rows.
These short, warm-cache samples cover reads only. Measure real snapshot sizes, simultaneous
saves, storage costs and expiry operations before deciding whether to retain the index.

## Ownership and names to review next

The following decisions use original names in the first column. Changes still under review
require a separate migration after workload measurements.

| Source tables | Decision and evidence |
|---|---|
| `spawn_events`, `spawn_conditions`, `spawn_condition_values` | [SpawnConditionManager](../../zone/spawn2.cpp) mixes authored event periods and conditions with updates to the next firing time, enabled state and strictness. Version 1 stores definitions in Content and a [keyed schedule](spawn-schedules.md) in Runtime. Keep the existing condition/value split. Test overdue events and zone handover. |
| `merchantlist`, `merchantlist_temp` | Version 1 uses `merchant_stock` and `merchant_resale_stock`. [Zone](../../zone/zone.cpp) loads the first by merchant and slot from Content. [ZoneDatabase](../../zone/zonedb.cpp) saves the second by NPC, zone and instance under zone ownership in Runtime. Combining them risks resetting authored stock. |
| `object`, `object_contents`, `sharedbank`, `guild_bank` | Keep placed objects in Content. Container items, account bank and guild bank remain in Character. [World containers](../../common/hs_world_container.cpp) track the last user and [SharedDatabase](../../common/shareddb.cpp) writes account-owned slots. Version 1 uses `object`, `world_container_items` and `shared_bank`. Preserve distinct access controls and ownership keys. |
| `group_id`, `group_leaders`, `raid_*` | `group_members` better describes `group_id`. Keep membership and leadership separate. [Warm recovery](../../common/hs_world_warm.cpp) reconciles these rows using online leases. Moving them to disposable Runtime would change survival guarantees. |
| `char_recipe_list`, `tradeskill_recipe`, `tradeskill_recipe_entries` | The converter uses `learned_recipes` for per-character progress. [Tradeskills](../../zone/tradeskills.cpp) checks learned state and successful attempts against Content definitions. Combining them would repeat ingredients per player. |
| `spell_globals`, `spell_buckets`, `quest_globals`, `data_buckets` | The first two describe scribing requirements. Consider a Content table keyed by spell and requirement kind. [Spell checks](../../zone/spells.cpp) use different comparisons and [independent rule switches](../../zone/client.cpp). Test both enabled together, missing keys and expired values. Keep actual quest and bucket values scoped separately. |
| `merc_inventory`, `mercs`, `merc_buffs` | Version 1 calls the first table `merc_equipment_templates`. [LoadMercenaryEquipment](../../zone/zonedb.cpp) selects by subtype and level range. Owned mercenaries and buffs stay in Character. |
| `player_event_logs`, event detail tables, `hs_event_summaries` | Keep separate in Logs. [Event processing](../../common/events/player_event_logs.cpp) writes optional details and expires by type and date. [Daily summaries](../../common/events/hs_event_summary.cpp) scan by date and ID. Test `(event_type_id, created_at)` for expiry against the existing plans. A character-first timeline index serves a different predicate. |

## Legacy disposition

| Tables | Recommendation |
|---|---|
| `bugs` and `bug_reports` | The [GM tool](../../zone/gm_commands/bugs.cpp) uses `bug_reports`. Compare [legacy fields](../../common/repositories/base/base_bugs_repository.h) with [current fields](../../common/repositories/base/base_bug_reports_repository.h). Archive the original records or import through an explicit status and date map with source IDs. Preserve unresolvable account identities and prevent duplicate imports. |
| `launcher`, `launcher_zones`, `perl_event_export_settings` | Retirement candidates for a Lua and zone-host installation. The [schema lists](../../common/database_schema.h) still expose them to the [dump service](../../common/database/database_dump_service.cpp). Check Spire, stack scripts, custom plugins and restore tooling before removing names from the lists. |
| `inventory_versions` | Review external tooling before retiring this metadata. It does not store inventory snapshots. |
| `qs_*`, `trader_audit` | Preserve Logs history. [Experience awards](../../zone/exp.cpp) still send `qs_player_aa_rate_hourly` writes under `QueryServ:PlayerLogAARate`. [Bazaar sales](../../zone/trading.cpp) can write `trader_audit` under `Bazaar:AuditTrail`. Verify both with the actual service grants. Review the remaining legacy logs individually before archiving. |

Before retiring any table, inventory all SQL consumers, views, grants, triggers,
routines, scheduled jobs and explicitly named dump targets. Record accesses across
normal play, restart, maintenance and optional features. Rehearse the archive and
restore, compare counts and checksums, then run the affected game and Spire workflows.
Keep removal in a separate reviewed migration with a rollback plan.
