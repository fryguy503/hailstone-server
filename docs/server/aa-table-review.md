# Alternate advancement table review

Keep the four AA definition tables in Content and earned ranks in Character. The server already
combines the definitions in memory. Flattening their storage would duplicate rows and change
publication, validation and rollback behavior. The following review covers native code, migration
history and the keys inspected on a development schema. It does not establish whether private
quests, Spire plugins or external reports still query a legacy table.

## Which tables are in use?

| Role and table | Disposition | Evidence |
|---|---|---|
| Content `aa_ability` | Keep the existing name and primary key `(id)`. | Domain 18 stores one definition, its eligibility and `first_rank_id`. The name is also an export path. |
| Content `aa_ranks` | Keep `(id)`. | Domain 19 stores one rank with cost, level, spell and chain links. One ability can have many ranks. |
| Content `aa_rank_effects` | Keep `(rank_id, slot)`. | Domain 20 hashes and publishes the complete set of effect slots for a rank. |
| Content `aa_rank_prereqs` | Keep `(rank_id, aa_id)`. | Domain 21 groups required ability IDs and point thresholds by rank. A rank can have several prerequisites independently of its effects. |
| Character `alternate_abilities` (formerly `character_alternate_abilities`) | Keep `(id, aa_id)`. Preserve rank level and charges. | [LoadAlternateAdvancement](../../zone/aa.cpp) loads one character. [SaveAA](../../zone/client.cpp) replaces owned rows. Purchases also schedule a save of the point balance in the same unit. |
| Character `character_leadership_abilities` (source name) | Keep separate. Check uniqueness by `(id, slot)`. | [ZoneDatabase](../../zone/zonedb.cpp) loads and saves a slot-indexed leadership array. It uses a different progression system from purchased ranks. |
| Character `character_shroud_stash_aa` (source name) | Keep durable and separate from current ranks. | [Shroud application and removal](../../zone/shroud.cpp) save the original ranks, install form ranks, then restore the originals. Losing the stash can lose progression. |
| Logs `player_event_aa_purchase` | Keep when event extraction is configured. | [Player events](../../common/events/player_event_logs.cpp) inserts purchase details and handles retention. [The management API](../../hs-control/api/player_events.cpp) reads the details by event link. |
| Logs `qs_player_aa_rate_hourly` | Keep the unique `(char_id, hour_time)` key. | [XP processing](../../zone/exp.cpp) sends an increment through QueryServ when `QueryServ:PlayerLogAARate` is enabled. Without a unique key, repeat increments create extra rows. |
| Logs `qs_player_aa_purchase_log` | Preserve as an archive candidate. | The converter recognizes this name. No active native writer was found. Check external queries and retention obligations before retirement. |

[ReadAaTables](../../common/content_build.cpp) reads all four repositories. [AA validation and hashing](../../common/content_aa.cpp)
and [the change editor](../../common/content_tables.cpp) use their separate keys. The [zone builder](../../zone/aa_build.cpp)
constructs the gameplay maps. Joining three effects to two prerequisites would emit six combinations
for one rank. Keeping both child sets separate avoids that multiplication. See the
[content registry](content-registry.md) for the publish and export contracts.

## Three ID meanings that must survive conversion

- `alternate_abilities.id` identifies the character. `aa_id` stores the **first rank ID** of the
  ability, and `aa_value` selects the rank level. Shrouds use the same encoding.
- `aa_rank_prereqs.aa_id` identifies an **ability**, while `rank_id` is the rank requiring it.
- `player_event_aa_purchase.aa_ability_id` contains the **purchased rank ID**. The purchase event
  in [zone/aa.cpp](../../zone/aa.cpp) sends `rank->id` and the extraction code copies it directly.

A bulk rename of all three fields to `ability_id` would mislead reports and foreign key migrations.
Before widening the rank range, check the unsigned 16-bit saved ID and shroud stash against the
32-bit content IDs, generated repositories and client encodings.

The six static shroud tables belong in Content as a group. They are `shroud_progressions`,
`shroud_branches`, `shroud_templates`, `shroud_template_abilities`, `shroud_template_items`
and `shroud_task_templates`. [Custom migration 8](../../utils/db/legacy/database_update_manifest_custom.h)
creates them alongside character data. Keep the old names readable on the Character connection.
The shroud catalog joins character unlocks and [task deletion checks](../../hs-control/changesets.cpp)
look for linked mission roles there. Test both service accounts with invoker views.

## Historical objects

[The upstream migration manifest](../../utils/db/legacy/database_update_manifest.h) refers to
`aa_actions`, `aa_effects` and `altadv_vars` in older migrations. No current native AA loader
was found for these tables. Migration 9086 retained `character_alternate_abilities_old` as a
reconciliation copy. The importer retains these four tables in Character as `archive_aa_actions`,
`archive_aa_effects`, `archive_altadv_vars` and `archive_alternate_abilities_old` when present.
Original names remain invoker views. Compare historical progression with earned ranks.
Never replay 9086 as cleanup.

The historical columns `aa_points_old` and `aa_points_spent_old` remain in the
[generated character repository](../../common/repositories/base/base_character_data_repository.h)
and [custom save code](../../common/repositories/character_data_repository.h). Retiring them requires
a coordinated code and schema migration. The separate `e_aa_effects` profile field is still read
and written in ZoneDatabase. Its name alone says nothing about use of the old `aa_effects` table.

## Performance priorities and verification

1. **Measure the extra nonunique index on `alternate_abilities(id)`.** The inspected primary key
   already begins with `id`. On a disposable restore, compare the character load and charge deletion
   query plans with and without the extra index. Measure replacement throughput and relog latency
   under the same workload. Keep the primary key. Check foreign key dependencies and the exact
   existing index name before retiring a redundant secondary index.
2. **Measure reverse spell validation separately.** [Reference checks](../../common/content_validate.cpp)
   filter `aa_rank_effects` by `effect_id`. Test a secondary index on that column only if the
   selective scan dominates publication time. Full AA builds intentionally read every definition.
3. **Validate identity and durability.** On a disposable conversion, compare the following count
   before and after the move using the corresponding names. Investigate missing first ranks
   individually. Disabled or custom content can require reconciliation. Do not delete unmatched rows.

```sql
-- After conversion, with peq and hs_dev_content as example schema names
SELECT COUNT(*) AS unresolved_saved_ranks
FROM peq.alternate_abilities AS owned
LEFT JOIN hs_dev_content.aa_ranks AS r ON r.id = owned.aa_id
WHERE r.id IS NULL OR NOT EXISTS (
    SELECT 1 FROM hs_dev_content.aa_ability AS a WHERE a.first_rank_id = owned.aa_id
);
```

Run [ContentAaTest](../../tests/content_aa_test.h) for validation, file construction, reload,
publication and key hashing. On an isolated server, buy a second rank, relog, check the point
balance and charges, apply and remove a shroud, then verify the original ranks. Exercise the
conditional QueryServ increment twice within one hour and confirm a single aggregate row.
These are rehearsal steps. The review itself made no database changes or benchmark claims.
