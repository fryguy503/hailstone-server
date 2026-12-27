# Convert a current EQEmu database to Hailstone

Use [hs_layout.py](../../utils/db/hs_layout.py) from the same checkout as World.
This is an offline import of a single MariaDB database. **Run it only on a disposable restore
in an isolated instance.** Conversion modifies that restore in place. The original server,
its credentials and its backup must remain independent and available for rollback.

## Where the data goes

With a restored database named `peq` and `--prefix hs_dev`, the result is four schemas
on the same MariaDB server. Keeping them together supports existing cross-schema transactions,
joins and views. [Database roles](databases.md) describes the ownership rules.

| Schema | Owner | Examples |
|---|---|---|
| `peq` | Character (Player in C++) | Accounts, inventory, corpses, transactions, owned bots, lockouts, progression, unknown custom tables |
| `hs_dev_content` | Content | Items, NPCs, zones, spells, quests, static bot and mercenary definitions |
| `hs_dev_logs` | Logs | Player events, petitions, audit history, legacy QueryServ records and selected Spire history |
| `hs_dev_runtime` | Dynamic / Runtime | Instances, dynamic zones, respawns, temporary merchants and global, zone and NPC buckets |

The original schema keeps updatable `MERGE` views under the moved names. Each row has one physical
owner. Invoker views require privileges on the underlying tables. They support legacy queries and
Spire access, but DDL, bulk operations and discovery of keys through views need separate testing.
After adding columns to moved tables, recreate the affected views with the new projection.

## Physical names and compatibility

The [C++ name registry](../../common/database/db_roles.cpp) supplies the same explicit mapping
to the converter and native tools. The original SQL names stay available for older queries,
Spire and quest scripts. Native repositories and dashboard routes use the new names. Use `SHOW FULL TABLES WHERE Table_type = 'BASE TABLE'`
to see the physical inventory. Column names such as `character_id` keep their existing meaning.

| Original | Physical table | Reason |
|---|---|---|
| `character_data` | Character `characters` | Identity and durable state |
| `character_buffs`, `character_skills` | Character `buffs`, `skills` | The schema already identifies the owner |
| `character_alternate_abilities` | Character `alternate_abilities` | Earned ranks stay separate from AA definitions |
| `character_spells`, `character_memmed_spells` | Character `spellbook`, `memorized_spells` | Learned spells and active slots have different keys |
| `spells_new` | Content `spells` | Spell definitions have an old-name view in both schemas |
| `character_tasks`, `character_achievements` | Character `task_progress`, `earned_achievements` | Keep authored task and achievement names available |
| `character_inventory`, `inventory` | Character `legacy_inventory`, `inventory` | Both may be present. Never combine their rows implicitly |
| `character_parcels`, `parcels` | Character `parcel_deliveries`, `parcels` | Disparate ownership and addressing |
| `merchantlist`, `merchantlist_temp` | Content `merchant_stock`, Runtime `merchant_resale_stock` | Authored stock and items sold back by players have different lifetimes |
| `object_contents`, `sharedbank` | Character `world_container_items`, `shared_bank` | Durable items with distinct owners |
| `merc_inventory` | Content `merc_equipment_templates` | Equipment definitions by subtype and level |
| `char_recipe_list` | Character `learned_recipes` | Tradeskill progression |

The plan includes every installed rename. Unknown extensions retain their names. An occupied
target or conflicting view stops the plan. Review the [table assessment](table-review.md)
and [AA assessment](aa-table-review.md) before changing assignments or archiving any data.

## Version 1 and deployment history

A fresh conversion writes manifest format 3 and sets `database.compact_names` in
`hailstorm.json`. It requires four distinct schemas on one MariaDB server. The game,
control service and World check the schema family and baseline receipt before startup.
Changing the version integers alone cannot create this layout. For a previous rehearsal,
start again from the monolithic backup. The verifier still accepts earlier manifests.

The [archived import tracks](../../utils/db/legacy/versions.h) finish the old upgrade on
the copy first. Only the explicit offline import command can select those manifests.
The [baseline step](../../utils/db/hs_baseline.py) checks the conversion lock, version row,
active deployments, publish hold, triggers and dependent foreign keys. It records counts
and checksums in `legacy-control.json`. Keep the original dump for the full history.

| Old table | Character base table | State at handoff |
|---|---|---|
| `db_version` | `db_version` | One `hailstone-v1` row with server and custom versions 1. Bots version 1 if installed, otherwise 0 |
| `hs_migrations_applied` | `schema_migrations` | One applied custom expand receipt for version 1 |
| `hs_releases` | `releases` | Empty |
| `hs_deploys` | `deployments` | Empty |
| `hs_deploy_steps` | `deployment_steps` | Empty |

The four historical control names have no aliases. When present, the temporary
`__pr5119_reward_id_map` and `__pr5119_reward_set_id_map` tables move out of the
database. The converter verifies their column types and writes the original DDL and
all integer rows to the private `legacy-reward-maps.json` before removing either table.
Read the archive with a tool that preserves unsigned 64-bit integers. Historical
achievement snapshots, backup records, audit events, accounts and game data stay intact.
Register a new release before using deployment or rollback tooling. Old deployment IDs
do not identify new runs. Start subsequent native migrations at version 2 in the active
[manifest](../../common/database/database_update_manifest_custom.h). Use physical names
and refresh any affected compatibility views. The v1 boot check does not replay historical SQL.

## Prepare a private rehearsal

1. Stop writers for the backup, including the launcher, game, QueryServ, jobs and management tools.
   Obtain a consistent backup including MyISAM tables, triggers, views, routines, events and binary
   data. A transaction-only dump cannot guarantee consistency for MyISAM. Save the server configs,
   grants, definers and old build separately. Verify that you can restore the backup.
2. Restore into an isolated MariaDB instance with the event scheduler off, preferably using the same
   database name, character set and collation. Inspect schema-qualified references and definers first.
   Keep the rehearsal network isolated from game services and the original database. Check row counts
   and critical character, currency, item and parcel totals against the backup before conversion.
   Allow space for table rebuilds, temporary files, indexes and binary logs.
3. Use a private migration account on the isolated server. It needs full visibility of tables, views,
   triggers, routines, events and connections, schema creation, DDL, DML and privileges to restore
   the original trigger definers. Missing metadata privileges can hide objects from preflight.
   Keep the three destination schemas absent. Leave all other database clients disconnected.
4. Copy `eqemu_config.json` and any `hailstorm.json` into a private input directory. Point
   `server.database` at the restore using explicit TCP `host`, `port`, `db`, `username` and
   `password`. Use an IP or DNS name other than `localhost` so both drivers use TCP.
   If configured, `server.qsdatabase` must point to the same restored database. Review any external
   QueryServ data separately. No existing Content, Runtime or Logs split is accepted.
5. Build this checkout in a **separate** Linux Ninja build tree per [BUILD.md](../../BUILD.md).
   Check where the AkkStack `n` shortcut writes before using it. Avoid overwriting any binary
   linked to the running stack. Use the standalone World binary from the new build.

Run the examples with Python 3.10 or newer from the repository root. Substitute a new private directory and the actual
restore name. The input runtime below is `$stage/input`. Files in this directory can contain
credentials, executable trigger SQL or private schema names. Keep them out of source control.

```sh
umask 077
stage="$HOME/hs-rehearsal"
python3 -m venv "$stage/venv"
py="$stage/venv/bin/python"
"$py" -m pip install -r utils/db/requirements.txt
"$py" utils/db/hs_layout.py plan --runtime "$stage/input" --prefix hs_dev \
    --table-report "$stage/tables.tsv" --export-triggers "$stage/review.json" > "$stage/plan.json"
```

## Review before conversion

`plan` uses a read-only session and never launches World. Inspect every table assignment, the
version tracks, engine changes, proposed SQL, missing repository columns and blockers. Optional
tables absent from the restore are excluded from column checks. A higher stock version can still
lack columns expected by this fork. Leave the version reset to the converter.

The optional private TSV lists every base table, estimated rows and allocated space, likely
native references, disposition, possible overlapping indexes and matching generated repository headers. Row estimates can be inaccurate.
The source scan matches literal SQL and repository names. It can miss generated queries, aliases,
plugins and external clients or include incidental text. Neither an empty estimate nor a missing
source match authorizes removal. Index hints are candidates to measure, never automatic drops.

Resolve cross-role foreign keys, scheduled events, unsupported engines, unknown migration history
and active legacy trader listings before retrying. Reconcile active listings in the original
software, then take a fresh backup. String item IDs cannot safely be cast to inventory serials.
If bot data is present, check the default ruleset enables any required bot migrations.

MariaDB cannot move tables with triggers attached. For each exported trigger, check the destination
schema, any `target_table` rename and every table and procedure reference. Same-schema renames
also require review when a trigger is attached. Change only `replacement_body` and `approved`.
For example, a trigger moving with `dynamic_zone_members` may need to call a procedure as
`CALL peq.procedure_name(...)` because routines stay in Character. Review SQL as privileged code.
Set `approved` to JSON `true` only after checking the body, definer privileges and call chain.
A changed source, target or order invalidates approval. Inspect existing views and routines
separately. No automatic SQL rewriting is attempted.

## Convert and verify before any startup

```sh
"$py" utils/db/hs_layout.py convert --runtime "$stage/input" --prefix hs_dev \
    --offline-copy peq --world "$PWD/build/bin/world" \
    --review "$stage/review.json" --out "$stage/ready"
"$py" utils/db/hs_layout.py verify --runtime "$stage/ready" \
    --manifest "$stage/ready/manifest.json"
```

The `--offline-copy` value must exactly match the restored schema. This check and the connection
check cannot prove that you selected a safe instance. The output directory must be new. Omit
`--review` only when no moving table has triggers. Omit `--world` only for a fully upgraded
restore with the expected ledger and no pending repairs. This skips native binary and engine checks.

1. Preflight runs again. The converter checks the World version in a temporary private runtime,
   converts MyISAM tables to InnoDB and applies targeted repairs in strict SQL mode. The native
   `world database:updates --phase all --skip-backup --import-legacy peq` uses the verified backup from preparation.
   It owns the migration ledger and moves legacy buckets after the schema is ready. The converter
   checks for residual runtime rows, missing columns and incomplete migration tracks. It also stops
   on missing source tables, changed counts in protected character tables or a changed total across
   the two bucket tables.
2. The converter seeds [Runtime spawn schedules](spawn-schedules.md) and rechecks the inventory.
   It adds missing history indexes to `player_event_logs` and `inventory_snapshots`. It retires the
   known duplicate index on `spawn2` only after checking its exact definition and foreign keys.
   It resets control history, updates table names in content drafts and records counts and extended
   checksums for the new baseline. A multi-table
   rename preserves base tables, keys and auto-increment values. The converter restores the reviewed
   triggers and creates compatibility views.
3. It verifies table ownership, row counts, checksums, InnoDB engines, foreign key endpoints,
   trigger definitions and order, and view definitions and access. Full scans can take time.
   These checks compare **after native migration** to **after the split**. Independently reconcile
   data changed by migrations against the original backup. The native `world database:engine-ddl`
   checks the split configuration before startup files are staged.
4. Keep `before.json`, `legacy-control.json`, `before-split.json`, `manifest.json` and the private review with the backup.
   `verify` is a read-only pre-start check. Expect checksums to change once writers start.

## Development startup and rollback

The tool never installs configs or starts services. The staged files contain migration credentials.
Replace them with restricted game, Content and QueryServ accounts before installing them in a
separate runtime. Use [the grants guide](hot-patch-ops.md) for audit and sealer separation.
The management account needs `SHOW VIEW` on renamed Character views for repair checks. Confirm
the Content reader can select both `spells_new` and `spells`, and cannot select `characters`.
The game and control accounts need to read the static shroud definitions in Content through
qualified queries. Test character repair, AA loading, spell publication and shroud removal.
The full v1 dump includes all four schemas in a single dump invocation. Use a backup
account with access to every base table and view. Preserve grants, routines and events separately.
Test a restore before cutover. A named player dump alone cannot restore the converted server.
Account for legacy log tables and underlying view access. Confirm original definers can execute
the procedures they call. Test grants as the actual service accounts.

Check addresses, login endpoints, ports, Spire settings and the binary paths. Keep automatic
updates, boot migrations and the launcher disabled. Start the new World and one test zone host
on isolated ports. Verify login, zoning, inventory save and reload, a trade, a parcel, spell
and pet buffs, static content, an instance join and leave, trigger side effects, event logging
and Spire reads. Restart and recheck persistence. Test backup and restore of **all four schemas**
together, creating base tables before dependent views. Rehearse once more from a fresh backup
before a final cutover.

**On failure, stop.** DDL can commit independently. Discard the failed rehearsal and start
from a clean restore and a new output directory. Do not run `world database:split`, its undo,
or `content_split.py` on this layout. To roll back before opening to players, return to the
untouched database, matching binaries and original configs. After accepting writes, reconcile
those changes before reverting.

## Repository coverage

Run the metadata audit using the staged runtime before installing service accounts.

```sh
"$py" utils/scripts/generators/repository_schema.py "$stage/ready" --audit
PYTHON="$py" perl utils/scripts/generators/repository-generator.pl "$stage/ready" spells base
```

The second command regenerates a source file. Review the diff before accepting it. The
generator reads base tables for each role, skips views and keeps established C++ class names.
Investigate key or column mismatches in `review`. Inspect `without_generated_header` for
handwritten repositories, external tables and missing adapters before generating anything.
Single-row operations on composite keys need every key part. Owner-wide operations need
an explicit filter. Bot and mercenary enable commands require the relevant tables to be
installed during import. Disabling either feature keeps all stored data.

## Regression tests and maintenance

```sh
"$py" -m unittest discover -s utils/db -p 'test_*.py'
"$py" -m unittest discover -s utils/scripts/tests -p 'test_hs_l*.py'
```

For integration tests, set `HS_LAYOUT_TEST_CONNECTION` to the path of a private JSON object
containing PyMySQL `host` (must be `127.0.0.1`), `port`, `user` and `password` with no database.
Use a throwaway MariaDB instance. These tests create and drop random fixture schemas and simulate
the World subprocess. A native rehearsal is still required.

Maintain the canonical role lists in `common/database/db_roles.cpp` and `common/database_schema.h`.
Review `kExternalLogs` in the C++ role registry and add fixture coverage when importing new forks.
Keep compatibility repairs in the two schema modules with regression tests. Ordinary Hailstone
changes still go through the native migration runner.
