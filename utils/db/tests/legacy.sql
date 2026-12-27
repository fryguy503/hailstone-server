-- Synthetic pre-Hailstone column shapes. Load only into a disposable schema.
-- These rows exercise the aliases, missing columns and nonzero duration backfill.
CREATE TABLE inventory (
    character_id INT UNSIGNED NOT NULL, slot_id MEDIUMINT UNSIGNED NOT NULL,
    item_id INT UNSIGNED NOT NULL, ornament_hero_model INT NOT NULL DEFAULT 0,
    PRIMARY KEY (character_id, slot_id)
) ENGINE=InnoDB;
INSERT INTO inventory VALUES (7, 22, 101, 3);
CREATE TABLE inventory_snapshots (
    time_index INT UNSIGNED NOT NULL, charid INT UNSIGNED NOT NULL,
    slotid MEDIUMINT UNSIGNED NOT NULL, itemid INT UNSIGNED NOT NULL,
    ornament_hero_model INT NOT NULL DEFAULT 0,
    PRIMARY KEY (time_index, charid, slotid)
) ENGINE=InnoDB;
INSERT INTO inventory_snapshots VALUES (10, 7, 22, 101, 3);

CREATE TABLE character_spells (
    id INT UNSIGNED NOT NULL PRIMARY KEY, spell_id INT UNSIGNED NOT NULL DEFAULT 0
) ENGINE=InnoDB;
INSERT INTO character_spells VALUES (7, 80001);
CREATE TABLE character_buffs (
    character_id INT UNSIGNED NOT NULL, slot_id TINYINT UNSIGNED NOT NULL,
    spell_id INT UNSIGNED NOT NULL, ticsremaining INT NOT NULL,
    dot_rune INT NOT NULL DEFAULT 0, PRIMARY KEY (character_id, slot_id)
) ENGINE=InnoDB;
INSERT INTO character_buffs VALUES (7, 1, 80001, 22, 16);

CREATE TABLE character_pet_buffs (
    char_id INT NOT NULL, pet INT NOT NULL, slot INT NOT NULL,
    spell_id INT NOT NULL, caster_level INT NOT NULL, castername VARCHAR(64) NOT NULL,
    ticsremaining INT NOT NULL, counters INT NOT NULL, numhits INT NOT NULL,
    rune INT NOT NULL, instrument_mod TINYINT UNSIGNED NOT NULL DEFAULT 10,
    PRIMARY KEY (char_id, pet, slot)
) ENGINE=InnoDB;
INSERT INTO character_pet_buffs VALUES (7, 1, 2, 123, 60, 'Caster', 13, 5, 4, 77, 12);

CREATE TABLE merc_buffs (
    MercBuffId INT UNSIGNED NOT NULL PRIMARY KEY, SpellId INT UNSIGNED NOT NULL,
    TicsRemaining INT NOT NULL, dot_rune INT NOT NULL DEFAULT 0,
    ExtraDIChance INT NOT NULL DEFAULT 0
) ENGINE=InnoDB;
INSERT INTO merc_buffs VALUES (3, 123, 45, 25, 1);
