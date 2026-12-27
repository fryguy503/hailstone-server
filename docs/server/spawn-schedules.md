# Spawn events and shared task recovery

## Version 1 spawn ownership

[Zone](../../zone/spawn2.cpp) loads authored `spawn_events` through the Content
connection. The seven maintained fields on each definition are the initial day,
month, year, hour, minute, enabled flag and strict flag. Those fields stay available
to the content publisher and existing editor when creating a definition.

The [schedule repository](../../common/repositories/spawn_event_schedules_repository.h)
reads current values from Runtime `spawn_event_schedules` through the game connection.
It fetches the zone's event IDs together. Each event has **one shared schedule**
keyed by `event_id`, as in the original server. The condition value remains
per instance in `spawn_condition_values`. Grant the game principal SELECT, INSERT
and UPDATE on the Runtime schedule table. A read-only Content replica does not
need these privileges.

| Situation | Behavior |
|---|---|
| Restart with a saved schedule | Load its next EQ time, enabled and strict state. Run the existing overdue-event logic. |
| New event or missing schedule row | Use the definition's initial fields. An all-zero next time starts one period from the current EQ time for an enabled event. |
| Mismatched zone, condition or period for the same event ID | Ignore the stale schedule. A subsequent save replaces it. |
| Failed schedule read | Refuse initial zone boot. Keep previous schedules on repop. |
| Local or cross-zone toggle | Save Runtime only. A failed write restores the previous local setting or suppresses the remote reload packet. |

A deleted definition has no event to load. Before reusing an event ID with the
same zone, condition and period for a different purpose, archive and clear its
Runtime row in a maintenance window. That combination cannot distinguish a new
event from an intentional restart. Retain Runtime backups when exact timetables
and script overrides must survive. Multiple instances continue to share one
event clock and can issue concurrent updates. Rehearse such zones separately.

## Upgrade and verification

The [offline converter](database-conversion.md) uses [hs_spawn.py](../../utils/db/hs_spawn.py)
on the upgraded, stopped restore before moving the four roles. It preserves
the legacy schedule as both the initial values and current state, checks row counts
and compares all persisted fields. An unexpected destination or divergent values
stop conversion. The source does not distinguish an operator's intended defaults
from the last script override. Review the defaults after import.

Test the following on an isolated converted copy before allowing players in.

1. Start with disabled, strict, overdue and all-zero events. Compare the first
   scheduled EQ time and condition values to expected results.
2. Toggle strictness without changing enabled state from another zone. Reboot the
   destination and verify the override. Check that Content values remain unchanged.
3. Restart and repop twice, checking that each event runs once per due time. Exercise
   ownership handover and confirm an old owner cannot commit a fenced write.
4. Stop the zone and simulate an absent schedule row. Verify fallback behavior.
   Separately refuse access to Runtime and confirm the zone fails closed.

## World startup

[Shared task restoration](../../world/shared_task_manager.cpp) groups saved activity
and dynamic-zone rows by the 64-bit shared task ID. It joins member names from
Character in a single projection. A missing character leaves the member's display
name empty and preserves the membership, leader flag and history. World indexes
the active task definitions and orders their objectives once before evaluating
each instance. Existing duplicate or missing activity ID checks still apply.
Completed history stays separate.

The [task suite](../../tests/task_state_test.h) covers grouping, colliding low 32 bits
and duplicate activity IDs. The [database fixtures](../../utils/db/test_hs_spawn.py)
exercise schedule seeding, mismatched state, upserts, member lookup and missing
characters on disposable MariaDB. They do not boot World, run real EQ clocks or
exercise a live handoff. For a cold-start comparison, use the same restore before
and after the change, record World recovery time and memory, and compare restored
member lists, progress and dynamic-zone links.
