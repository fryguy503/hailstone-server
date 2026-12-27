# Table ownership and performance review

This review uses the names from the imported schema so operators can find the original
queries. The [conversion runbook](database-conversion.md) covers the physical move.
Recommendations below require a rehearsal on a restore. No table is dropped on the
strength of a source search. See the [AA review](aa-table-review.md) for rank storage
and the `--table-report` option for an inventory of the specific restore.

## First priorities

1. **Protect inventory restores.** [ZoneDatabase](../../zone/zonedb.cpp) writes
   `inventory_snapshots` from `inventory`. The comparison queries now match
   `charid/slotid/itemid` to `character_id/slot_id/item_id` explicitly and order both
   results by slot for the [GM command](../../zone/gm_commands/invsnapshot.cpp).
   The comparison covers slot and item IDs only. It cannot prove equality of charges,
   augments or GUIDs. `RestoreCharacterInvSnapshot` validates, deletes and reinserts
   with no local transaction. Before using restore, verify the outer save boundary
   or add a strict transaction with locked snapshot rows, a character ownership check,
   count verification and rollback. Test a failed insert and lost commit response.
2. **Keep live inventory and snapshots separate in Character.** The legacy primary
   key starts with `time_index`, useful for [global expiry](../../common/database.cpp).
   The converter targets `(charid, time_index, slotid)` after column normalization
   for per-character list, comparison and cleanup. Check `EXPLAIN` for
   `ListCharacterInvSnapshots` and measure snapshot insertion cost too. A shorter
   secondary key may already supply this order through InnoDB's primary key suffix.
3. **Optimize shared-task recovery before merging tables.**
   [LoadSharedTaskState](../../world/shared_task_manager.cpp) fetches all current
   members, activities and dynamic-zone links, then scans each collection again for
   each task. Group each collection by `shared_task_id` once and fetch only character
   ID and name into a lookup map. Preserve activity order, leader flags and member
   history. Keep completed tables separate so old tasks stay out of World startup.
   Compare cold boot duration, peak memory and restored memberships at increasing
   task counts.
4. **Audit redundant indexes.** On the restore compare the two apparent
   `spawn2(spawngroupID)` indexes including uniqueness, column prefix, order and
   foreign key dependencies. Test whether the standalone `account_kill_counts(account_id)`
   and `character_skills(id)` indexes still earn their write cost alongside primary
   keys beginning with those columns. Check query hints and covering plans. Drop
   only one verified duplicate per rehearsal and keep its exact recreation SQL.

## Character ownership requires a separate repair

The converter moves entire base tables. It does not use the [generic character copy and
hard-delete loops](../../common/database.cpp). Avoid those operations on valuable data until
their [key list](../../common/database_schema.h) has independent regression coverage.

- `character_corpses.id` identifies a corpse. Its owner is `charid`. Selecting by corpse ID
  equal to a character ID can target a different owner's corpse. Handle `corpse_items` by
  its parent key and define what can be copied without duplicating items.
- `character_parcels_containers.id` identifies a child row. Follow `parcels_id` to the
  owning delivery and remap the parent on any authorized copy. Never match a child ID
  to a character ID. Keep the parcel and its children in the same transaction.
- The current pet buff schema uses `character_id` where the generic list still expects
  `char_id`. Check the older layouts separately before changing the common list.

Test with two owners, deliberately overlapping unrelated IDs, multiple children, an
interrupted copy and a failed delete. Confirm the second owner's rows remain unchanged.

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

Except for learned recipes, these are suggestions for a later migration. Avoid assigning one short name
to two concepts when both remain reachable from the original schema.

| Source tables | Decision and evidence |
|---|---|
| `spawn_events`, `spawn_conditions`, `spawn_condition_values` | [SpawnConditionManager](../../zone/spawn2.cpp) mixes authored event periods and conditions with updates to the next firing time, enabled state and strictness. Split event definitions into Content and a keyed schedule in Runtime only after specifying how overrides survive restarts. Keep the existing condition/value split. Test overdue events and zone handover. |
| `merchantlist`, `merchantlist_temp` | Consider `merchant_stock` and `merchant_resale_stock`. [Zone](../../zone/zone.cpp) loads the first by merchant and slot from Content. [ZoneDatabase](../../zone/zonedb.cpp) saves the second by NPC, zone and instance under zone ownership in Runtime. Combining them risks resetting authored stock. |
| `object`, `object_contents`, `sharedbank`, `guild_bank` | Keep placed objects in Content. Container items, account bank and guild bank remain in Character. [World containers](../../common/hs_world_container.cpp) track the last user and [SharedDatabase](../../common/shareddb.cpp) writes account-owned slots. Consider `world_objects`, `world_container_items` and `shared_bank`. Preserve distinct access controls and ownership keys. |
| `group_id`, `group_leaders`, `raid_*` | `group_members` better describes `group_id`. Keep membership and leadership separate. [Warm recovery](../../common/hs_world_warm.cpp) reconciles these rows using online leases. Moving them to disposable Runtime would change survival guarantees. |
| `char_recipe_list`, `tradeskill_recipe`, `tradeskill_recipe_entries` | The converter uses `learned_recipes` for per-character progress. [Tradeskills](../../zone/tradeskills.cpp) checks learned state and successful attempts against Content definitions. Combining them would repeat ingredients per player. |
| `spell_globals`, `spell_buckets`, `quest_globals`, `data_buckets` | The first two describe scribing requirements. Consider a Content table keyed by spell and requirement kind. [Spell checks](../../zone/spells.cpp) use different comparisons and [independent rule switches](../../zone/client.cpp). Test both enabled together, missing keys and expired values. Keep actual quest and bucket values scoped separately. |
| `merc_inventory`, `mercs`, `merc_buffs` | `merc_equipment_templates` clarifies the first table. [LoadMercenaryEquipment](../../zone/zonedb.cpp) selects by subtype and level range. Owned mercenaries and buffs stay in Character. |
| `player_event_logs`, event detail tables, `hs_event_summaries` | Keep separate in Logs. [Event processing](../../common/events/player_event_logs.cpp) writes optional details and expires by type and date. [Daily summaries](../../common/events/hs_event_summary.cpp) scan by date and ID. Test `(event_type_id, created_at)` for expiry against the existing plans. A character-first timeline index serves a different predicate. |

## Legacy disposition

| Tables | Recommendation |
|---|---|
| `bugs` and `bug_reports` | The [GM tool](../../zone/gm_commands/bugs.cpp) uses `bug_reports`. Compare [legacy fields](../../common/repositories/base/base_bugs_repository.h) with [current fields](../../common/repositories/base/base_bug_reports_repository.h). Archive the original records or import through an explicit status and date map with source IDs. Preserve unresolvable account identities and prevent duplicate imports. |
| `launcher`, `launcher_zones`, `perl_event_export_settings` | Retirement candidates for a Lua and zone-host installation. The [schema lists](../../common/database_schema.h) still expose them to the [dump service](../../common/database/database_dump_service.cpp). Check Spire, stack scripts, custom plugins and restore tooling before removing names from the lists. |
| `inventory_versions` | Retain as version metadata pending an audit of external tooling. [Custom migration 26](../../common/database/database_update_manifest_custom.h) still accounts for it. It does not store inventory snapshots. |
| `qs_*`, `trader_audit` | Preserve Logs history. [Experience awards](../../zone/exp.cpp) still send `qs_player_aa_rate_hourly` writes under `QueryServ:PlayerLogAARate`. [Bazaar sales](../../zone/trading.cpp) can write `trader_audit` under `Bazaar:AuditTrail`. Verify both with the actual service grants. Review the remaining legacy logs individually before archiving. |

Before retiring any table, inventory all SQL consumers, views, grants, triggers,
routines, scheduled jobs and explicitly named dump targets. Record accesses across
normal play, restart, maintenance and optional features. Rehearse the archive and
restore, compare counts and checksums, then run the affected game and Spire workflows.
Keep removal in a separate reviewed migration with a rollback plan.
