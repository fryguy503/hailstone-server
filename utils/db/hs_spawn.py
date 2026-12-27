"""Separate active EQ-time schedules from authored spawn events on the offline restore."""

FIELDS = (
    "zone", "cond_id", "period", "next_minute", "next_hour", "next_day", "next_month", "next_year",
    "enabled", "strict",
)
TABLE = "spawn_event_schedules"


def prepare(cur, db):
    """Run after World upgrades the isolated copy and before assigning the four schemas.

    Keep original values in Content for the initial schedule of new events. Seed the
    Runtime table from those values to preserve the exact next tick and overrides.
    """
    cur.execute("SELECT DATABASE()")
    if cur.fetchone()[0] != db:
        raise ValueError("Spawn migration requires the selected offline restore")
    cur.execute("""SELECT TABLE_NAME, ENGINE FROM information_schema.TABLES
                   WHERE TABLE_SCHEMA=%s AND TABLE_NAME IN ('spawn_events', 'spawn_event_schedules')""", (db,))
    tables = dict(cur.fetchall())
    if not tables:
        return
    if tables.get("spawn_events") != "InnoDB":
        raise ValueError("Spawn event definitions must be an InnoDB table on the restore")

    if TABLE in tables:
        # Never replace an operator's table. Only an already matching copy can pass.
        cur.execute("""SELECT COLUMN_NAME, DATA_TYPE, IS_NULLABLE, COLUMN_TYPE LIKE '%%unsigned%%'
                       FROM information_schema.COLUMNS
                       WHERE TABLE_SCHEMA=%s AND TABLE_NAME='spawn_event_schedules' ORDER BY ORDINAL_POSITION""",
                    (db,))
        shape = tuple(cur.fetchall())
        expected = []
        for field in ("event_id", *FIELDS):
            kind = "int" if field in ("event_id", "cond_id", "period", "next_year") else "tinyint"
            expected.append((field, "varchar" if field == "zone" else kind, "NO",
                             int(field not in ("zone", "enabled", "strict"))))
        cur.execute("""SELECT COLUMN_NAME FROM information_schema.STATISTICS
                       WHERE TABLE_SCHEMA=%s AND TABLE_NAME='spawn_event_schedules' AND INDEX_NAME='PRIMARY'
                       ORDER BY SEQ_IN_INDEX""", (db,))
        if (tables[TABLE] != "InnoDB" or shape != tuple(expected)
                or tuple(c for c, in cur.fetchall()) != ("event_id",)):
            raise ValueError("Existing spawn_event_schedules has an unknown layout")
    else:
        cur.execute("""CREATE TABLE spawn_event_schedules (
            event_id INT UNSIGNED NOT NULL,
            zone VARCHAR(255) NOT NULL,
            cond_id INT UNSIGNED NOT NULL,
            period INT UNSIGNED NOT NULL,
            next_minute TINYINT UNSIGNED NOT NULL,
            next_hour TINYINT UNSIGNED NOT NULL,
            next_day TINYINT UNSIGNED NOT NULL,
            next_month TINYINT UNSIGNED NOT NULL,
            next_year INT UNSIGNED NOT NULL,
            enabled TINYINT NOT NULL,
            strict TINYINT NOT NULL,
            PRIMARY KEY (event_id)
        ) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4""")
        fields = ", ".join(FIELDS)
        cur.execute(f"INSERT INTO spawn_event_schedules (event_id, {fields}) SELECT id, {fields} FROM spawn_events")

    mismatches = " OR ".join(f"NOT (s.{f} <=> e.{f})" for f in FIELDS if f != "zone")
    cur.execute(f"""SELECT (SELECT COUNT(*) FROM spawn_events), (SELECT COUNT(*) FROM spawn_event_schedules),
                    EXISTS (SELECT 1 FROM spawn_events e LEFT JOIN spawn_event_schedules s ON s.event_id=e.id
                            WHERE s.event_id IS NULL OR NOT (BINARY s.zone <=> BINARY e.zone) OR {mismatches})""")
    total, copied, mismatch = cur.fetchone()
    if total != copied or mismatch:
        raise ValueError("Spawn schedules differ from the source. Reconcile the isolated restore.")
