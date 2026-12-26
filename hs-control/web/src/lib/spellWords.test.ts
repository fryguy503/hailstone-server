import { describe, expect, it } from 'vitest';
import type { SpellSlot } from './layouts/spellSlots';
import {
	calcBuffDuration,
	calcSpellEffectValue,
	describeDuration,
	describeSlot,
	describeSpell,
	formatTicks,
	isBeneficialSpell,
	isBlankSlot,
	spellMinimumLevel,
} from './spellWords';

function makeSlot(
	effectId: number | string,
	base = 0,
	limit = 0,
	max = 0,
	formula = 100,
	slot = 1,
): SpellSlot {
	return {
		slot,
		effectId: String(effectId),
		effectName: '',
		base: String(base),
		limit: String(limit),
		max: String(max),
		formula: String(formula),
	};
}

describe('calcSpellEffectValue (zone/spell_effects.cpp)', () => {
	it.each([
		// [formula, base, max, level, expected]
		[0, 50, 0, 60, 50],
		[100, -100, 0, 60, -100],
		[60, 550, 0, 60, 5],
		[70, -450, 0, 60, -4],
		// 1-99: ubase + level * formula
		[5, 10, 0, 20, 110],
		[10, -20, 150, 20, -150],
		// 101-105
		[101, 10, 0, 25, 22],
		[102, -100, 140, 60, -140], // negative base, positive max (EQ nuke)
		[102, -40, -60, 30, -60], // both negative, capped downward
		[102, -40, -80, 15, -55], // both negative, uncapped
		[103, 10, 0, 20, 50],
		[104, 10, 0, 20, 70],
		[105, 10, 0, 20, 90],
		// 109-119, 121
		[109, 10, 0, 25, 16],
		[110, 10, 0, 25, 14],
		[111, 20, 0, 20, 44],
		[112, 20, 0, 30, 68],
		[113, 20, 0, 40, 80],
		[114, 20, 0, 50, 110],
		[115, 10, 0, 15, 10],
		[115, 10, 0, 20, 45],
		[116, 10, 0, 30, 70],
		[117, 10, 0, 40, 88],
		[118, 10, 0, 50, 130],
		[119, 10, 0, 40, 15],
		[121, 10, 0, 30, 20],
		// 124-132 (level > 50)
		[124, 10, 0, 50, 10],
		[124, 10, 0, 60, 20],
		[125, 10, 0, 60, 30],
		[126, 10, 0, 60, 40],
		[127, 10, 0, 60, 50],
		[128, 10, 0, 60, 60],
		[129, 10, 0, 60, 110],
		[130, 10, 0, 60, 160],
		[131, 10, 0, 60, 210],
		[132, 10, 0, 60, 260],
		// 139-144
		[139, 10, 0, 40, 15],
		[140, 10, 0, 40, 20],
		[141, 10, 0, 40, 25],
		[142, 10, 0, 40, 30],
		[143, 10, 0, 40, 40],
		[144, 10, 0, 50, 710],
		// 201, 203
		[201, 10, 99, 60, 99],
		[203, 10, 42, 60, 42],
		// 2000-2650
		[2002, 10, 0, 5, 110],
	])('formula %i (base=%i, max=%i, level=%i) => %i', (formula, base, max, level, expected) => {
		const res = calcSpellEffectValue(formula, base, max, level);
		expect(res).toEqual({ kind: 'fixed', value: expected });
	});

	it('describes tick-dependent, random, HP-ratio, and unknown formulas in words', () => {
		expect(calcSpellEffectValue(122, -11, -255, 60)).toMatchObject({
			kind: 'tick',
			step: 12,
			text: 'depends on ticks remaining: raw value -11 increases by 12 per elapsed tick, clamped to a minimum of -255, positive results become negative; value at zero elapsed ticks -11',
		});
		expect(calcSpellEffectValue(107, 20, 0, 60)).toMatchObject({
			kind: 'tick',
			step: 1,
			text: 'depends on ticks remaining: raw value 20 decreases by 1 per elapsed tick; value at zero elapsed ticks 20',
		});
		expect(calcSpellEffectValue(1015, -5, 0, 60)).toMatchObject({
			kind: 'tick',
			step: 15,
			text: 'depends on ticks remaining: raw value 5 decreases by 15 per elapsed tick, positive results become negative; value at zero elapsed ticks -5',
		});
		expect(calcSpellEffectValue(123, -10, 50, 60)).toMatchObject({
			kind: 'random',
			min: -50,
			max: -10,
			text: 'a random signed value between -50 and -10',
		});
		expect(calcSpellEffectValue(137, 100, 0, 60).kind).toBe('hp');
		expect(calcSpellEffectValue(138, 100, 0, 60).kind).toBe('hp');
		expect(calcSpellEffectValue(1999, 5, 10, 60)).toMatchObject({ kind: 'unknown', value: 0 });
		expect(calcSpellEffectValue(1999, 5, 3, 60)).toMatchObject({ kind: 'unknown', value: 3 });
	});
	it.each([
		[107, 1], [108, 2], [120, 5], [122, 12], [1001, 1], [1998, 998],
	])('describes formula %i using elapsed tick progression', (formula, step) => {
		expect(calcSpellEffectValue(formula, 20, 10, 60)).toMatchObject({
			kind: 'tick',
			text: `depends on ticks remaining: raw value -20 increases by ${step} per elapsed tick, clamped to a minimum of 10; value at zero elapsed ticks 10`,
		});
	});

});

describe('calcBuffDuration (zone/spells.cpp)', () => {
	it.each([
		// [level, formula, cap, expectedTicks]
		[60, 0, 0, 0],
		[2, 1, 0, 1],
		[10, 1, 0, 5],
		[2, 2, 0, 6],
		[10, 2, 0, 10],
		[10, 3, 200, 200],
		[10, 4, 0, 50],
		[60, 5, 0, 2],
		[10, 6, 0, 7],
		[20, 7, 15, 15],
		[20, 8, 0, 30],
		[20, 9, 0, 50],
		[20, 10, 0, 70],
		[10, 11, 0, 390],
		[4, 12, 0, 1],
		[20, 12, 0, 5],
		[20, 13, 0, 90],
		[20, 14, 0, 110],
		[20, 15, 0, 300],
		[60, 50, 10, -1],
		[60, 51, 10, -4],
		[60, 250, 0, 250],
		[60, 250, 100, 100],
		[60, 250, -2, -2],
		[60, 99, 0, 0],
	])('level %i, formula %i, cap %i => %i ticks', (level, formula, cap, expected) => {
		expect(calcBuffDuration(level, formula, cap)).toBe(expected);
	});

	it('formats ticks into readable durations', () => {
		expect(formatTicks(0)).toBe('instant');
		expect(formatTicks(1)).toBe('1 tick (6s)');
		expect(formatTicks(10)).toBe('10 ticks (1m)');
		expect(formatTicks(15)).toBe('15 ticks (1m 30s)');
		expect(formatTicks(600)).toBe('600 ticks (1h)');
		expect(formatTicks(-1)).toBe('permanent (until cancelled or dispelled)');
		expect(formatTicks(-4)).toBe('permanent while in aura range');
	});
});

describe('describeSlot', () => {
	it.each([
		// [label, slot, level, context, expected]
		['direct damage nuke', makeSlot(0, -100, 0, 200, 102), 60, { isBuff: false }, 'Deals 160 damage.'],
		['direct heal', makeSlot(0, 150, 0, 0, 100), 60, { isBuff: false }, 'Heals for 150 HP.'],
		['DoT per tick', makeSlot(0, -50, 0, 0, 100), 60, { isBuff: true }, 'Deals 50 damage per tick.'],
		['HP regen per tick', makeSlot(0, 12, 0, 0, 100), 60, { isBuff: true }, 'Restores 12 HP per tick.'],
		['Splurt tick DoT', makeSlot(0, -11, 0, -255, 122), 60, { isBuff: true }, 'Changes HP (depends on ticks remaining: raw value -11 increases by 12 per elapsed tick, clamped to a minimum of -255, positive results become negative; value at zero elapsed ticks -11) per tick.'],
		['Heal over time', makeSlot(100, 250, 0, 0, 100), 60, { isBuff: true }, 'Heals for 250 HP per tick.'],
		['Complete heal', makeSlot(101, 1, 0, 0, 100), 60, {}, 'Completely heals target (up to 7500 HP).'],
		['AC buff', makeSlot(1, 30, 0, 0, 100), 60, {}, 'Increases AC by 30.'],
		['AC debuff', makeSlot(1, -20, 0, 0, 100), 60, {}, 'Decreases AC by 20.'],
		['ATK buff', makeSlot(2, 45, 0, 0, 100), 60, {}, 'Increases ATK by 45.'],
		['SoW movement', makeSlot(3, 55, 0, 0, 100), 60, {}, 'Increases movement speed by 55%.'],
		['Snare movement', makeSlot(3, -40, 0, -60, 102), 30, {}, 'Decreases movement speed by 60% (snare).'],
		['STR buff', makeSlot(4, 25, 0, 0, 100), 60, {}, 'Increases STR by 25.'],
		['All stats buff', makeSlot(159, 15, 0, 0, 100), 60, {}, 'Increases all stats by 15.'],
		['Resist fire', makeSlot(46, 40, 0, 0, 100), 60, {}, 'Increases Fire resist by 40.'],
		['Resist all debuff', makeSlot(111, -30, 0, 0, 100), 60, {}, 'Decreases Magic, Fire, Cold, Poison and Disease resists by 30.'],
		['Mana regen', makeSlot(15, 10, 0, 0, 100), 60, { isBuff: true }, 'Restores 10 mana per tick.'],
		['Endurance drain', makeSlot(189, -25, 0, 0, 100), 60, { isBuff: false }, 'Drains 25 endurance.'],
		['Haste', makeSlot(11, 160, 0, 0, 100), 60, {}, 'Increases attack speed by 60% (haste).'],
		['Slow', makeSlot(11, 30, 0, 0, 100), 60, {}, 'Decreases attack speed by 70% (slow).'],
		['Overhaste', makeSlot(119, 15, 0, 0, 100), 60, {}, 'Increases attack speed (overhaste) by 15%.'],
		['Invisibility', makeSlot(12, 1, 0, 0, 100), 60, {}, 'Grants invisibility (level 1).'],
		['Invis vs undead', makeSlot(28, 1, 0, 0, 100), 60, {}, 'Grants invisibility versus undead (level 1).'],
		['Stun', makeSlot(21, 4000, 0, 55, 100), 60, {}, 'Stuns target for 4s (up to level 55).'],
		['Charm', makeSlot(22, 1, 0, 53, 100), 60, {}, 'Charms target up to level 53.'],
		['Fear', makeSlot(23, 1, 0, 55, 100), 60, {}, 'Fears target up to level 55.'],
		['Mez', makeSlot(31, 1, 0, 60, 100), 60, {}, 'Mesmerizes target up to level 60.'],
		['Root', makeSlot(99, -10000, 0, 0, 100), 60, {}, 'Roots target in place.'],
		['Dispel detrimental', makeSlot(154, 950, 0, 0, 100), 60, {}, 'Attempts to dispel one detrimental effect (95% chance per eligible buff).'],
		['Cure poison', makeSlot(36, -16, 0, 0, 100), 60, {}, 'Cures 16 poison counters.'],
		['Apply disease', makeSlot(35, 9, 0, 0, 100), 60, {}, 'Applies 9 disease counters.'],
		['Summon item', makeSlot(32, 13006, 0, 0, 20), 60, {}, 'Summons item #13006 (requested stack size 20, if stackable).'],
		['Summon pet', makeSlot(33, 1, 0, 0, 100), 60, { teleportZone: 'SumWaterR2' }, 'Summons a pet (SumWaterR2).'],
		['Summon corpse', makeSlot(91, 65, 0, 0, 100), 60, {}, "Summons target's corpse in the same zone (up to level 65)."],
		['Teleport', makeSlot(83, 0, 0, 0, 100), 60, { teleportZone: 'commons' }, 'Teleports target to commons.'],
		['Bind affinity', makeSlot(25, 1, 0, 0, 100), 60, {}, "Binds target's recall point."],
		['Gate', makeSlot(26, 100, 2, 0, 100), 60, {}, 'Returns target to bind point 1 (100% chance).'],
		['Illusion', makeSlot(58, 60, 0, 0, 100), 60, {}, 'Changes appearance to race #60.'],
		['Damage shield', makeSlot(59, -24, 0, 0, 100), 60, {}, 'Deals 24 damage to melee attackers (damage shield).'],
		['Reverse DS', makeSlot(121, -15, 0, 0, 100), 60, {}, 'Reverse damage shield of -15 per melee hit.'],
		['Melee rune', makeSlot(55, 800, 0, 0, 100), 60, {}, 'Absorbs up to 800 melee damage (rune).'],
		['Magic rune', makeSlot(78, 500, 0, 0, 100), 60, {}, 'Absorbs up to 500 spell damage (magic rune).'],
		['Mitigate melee', makeSlot(162, 50, 500, 5000, 100), 60, {}, 'Mitigates 50% of incoming melee damage (up to 500 per hit), up to 5000 total.'],
		['Levitate', makeSlot(57, 1, 0, 0, 100), 60, {}, 'Grants levitation.'],
		['See invis', makeSlot(13, 1, 0, 0, 100), 60, {}, 'Grants see invisible (level 1).'],
		['Water breathing', makeSlot(14, 1, 0, 0, 100), 60, {}, 'Grants water breathing.'],
		['Weapon proc', makeSlot(85, 1234, 50, 0, 100), 60, {}, 'Adds melee weapon proc: spell #1234 (+50% proc rate mod).'],
		['Improved damage focus', makeSlot(124, 1, 35, 0, 100), 60, {}, 'Increases spell damage by 1% to 35% (modern focus; base 1, limit 35; classic focus ignores limit).'],
		['Focus max level limit', makeSlot(134, 65, 5, 0, 100), 60, {}, 'Focus limit: max spell level 65 (-5% effectiveness per level over).'],
		['Focus resist limit', makeSlot(135, 2, 0, 0, 100), 60, {}, 'Focus limit: only Fire resist spells.'],
		['Focus effect exclude', makeSlot(137, -100, 0, 0, 100), 60, {}, 'Focus limit: excludes spells with Heal Over Time (100).'],
		['Skill damage mod', makeSlot(185, 25, 8, 0, 100), 60, {}, 'Increases Backstab damage by 25%.'],
		['Crit chance all skills', makeSlot(169, 15, -1, 0, 100), 60, {}, 'Increases all melee skills critical hit chance by 15%.'],
		['Avoid melee', makeSlot(172, 20, 0, 0, 100), 60, {}, 'Increases melee avoidance chance by 20%.'],
		['Resurrection', makeSlot(81, 96, 0, 0, 100), 60, {}, 'Resurrects target player corpse restoring 96% of lost experience.'],
		['Stacking block', makeSlot(148, 69, 0, 1000, 202), 60, {}, 'Blocks new beneficial buffs with Total HP (69) in slot 2 if value is below 1000.'],
		['Stacking overwrite', makeSlot(149, 1, 0, 50, 204), 60, {}, 'Overwrites existing buffs with Armor Class (1) in slot 4 if value is below 50.'],
		['Trigger on cast', makeSlot(339, 100, 4567, 0, 100), 60, {}, 'Gives 100% chance to cast spell #4567 when casting a matching spell.'],
		['Max HP flat', makeSlot(69, 500, 0, 0, 100), 60, {}, 'Increases max HP by 500.'],
		['Max HP percent', makeSlot(214, 1500, 0, 0, 100), 60, {}, 'Increases max HP by 15%.'],
		['Dynamic invisibility', makeSlot(12, 5, 0, 10, 137), 60, {}, 'Invisibility (12): base 5, limit 0, max 10, formula 137'],
		['Dynamic rune count', makeSlot(163, 3, 0, 20, 123), 60, {}, 'Negate Attacks (163): base 3, limit 0, max 20, formula 123'],
		['Tick direction with positive base', makeSlot(1, 20, 0, 5, 108), 60, {}, 'Changes AC (depends on ticks remaining: raw value -20 increases by 2 per elapsed tick, clamped to a minimum of 5; value at zero elapsed ticks 5).'],
		['Random range with negative cap', makeSlot(1, -10, 0, -5, 123), 60, {}, 'Changes AC (a random signed value between -5 and -5).'],
		['Random range with downward cap', makeSlot(1, 10, 0, 3, 123), 60, {}, 'Changes AC (a random signed value between 3 and 10).'],
		['Missing HP with signed cap', makeSlot(0, -100, 0, 50, 137), 60, {}, 'Changes HP (scales with missing HP (signed value -50 to 0)).'],
		['Current HP can deal damage with positive base', makeSlot(0, 100, 0, 0, 138), 60, {}, 'Changes HP (scales with current HP up to half maximum HP (signed value -100 to 0)).'],
		['Current HP clamped upward', makeSlot(0, 100, 0, 20, 138), 60, {}, 'Changes HP (scales with current HP up to half maximum HP (signed value 20 to 20)).'],
		['Unknown formula on known effect', makeSlot(1, 3, 7, 5, 1999), 60, {}, 'Armor Class (1): base 3, limit 7, max 5, formula 1999 (unrecognized formula).'],
		['Unknown formula on unhandled effect', makeSlot(221, 3, 7, 5, 1999), 60, {}, 'Packrat (221): base 3, limit 7, max 5, formula 1999 (unrecognized formula).'],
		['Melee damage mitigation', makeSlot(168, -20), 60, {}, 'Decreases incoming melee damage by 20%.'],
		['Melee damage vulnerability', makeSlot(168, 20), 60, {}, 'Increases incoming melee damage by 20%.'],
		['Stackable slow', makeSlot(371, -15), 60, {}, 'Decreases attack speed by 15% (stackable slow).'],
		['Spell damage shield', makeSlot(157, -25), 60, {}, 'Deals 25 damage to casters of incoming spells (spell damage shield).'],
		['Positive spell damage shield', makeSlot(157, 25), 60, {}, 'Spell Damage Shield (157): base 25, limit 0, max 0, formula 100'],
		['Positive melee damage shield', makeSlot(59, 25), 60, {}, 'Heals melee attackers for 25 HP (positive damage shield).'],
		['Lull', makeSlot(18, 15), 60, {}, 'Lull (18): no standalone aggro-radius modification.'],
		['Purify', makeSlot(291, 4), 60, {}, 'Removes eligible detrimental effects from the first 4 buff slots, excluding charm, fear, resurrection and revival sickness.'],
		['Dispel beneficial', makeSlot(209, 955), 60, {}, 'Attempts to dispel one beneficial effect (95.5% chance per eligible buff).'],
		['Summon into bag', makeSlot(109, 42, 0, 0, 250), 60, {}, 'Summons item #42 (requested stack size 250, if stackable).'],
		['Flat damage focus', makeSlot(286, 10, 0, 0, 102), 60, {}, 'Adds 10 flat spell damage.'],
		['Flat damage focus v2', makeSlot(462, 10, 0, 0, 102), 60, {}, 'Adds 10 flat spell damage.'],
		['Duration ticks focus', makeSlot(287, 2, 0, 0, 102), 60, {}, 'Increases spell duration by 2 ticks.'],
		['Flat heal focus', makeSlot(392, 10, 0, 0, 102), 60, {}, 'Adds 10 flat healing.'],
		['Reuse focus', makeSlot(310, 1999), 60, {}, 'Reduces spell reuse time by 1s.'],
		['Melee accuracy', makeSlot(216, 50), 60, {}, 'Increases melee accuracy rating by 50.'],
		['Combat skill focus limit', makeSlot(311, 1), 60, {}, 'Focus limit: requires both combat-skill and combat-proc classification.'],
		['Damage focus v2', makeSlot(461, 5, 10), 60, {}, 'Increases spell damage by 5% to 10% (modern focus; base 5, limit 10; classic focus ignores limit).'],
		['Heal focus', makeSlot(125, 5, 10), 60, {}, 'Increases healing by 5% to 10% (modern focus; base 5, limit 10; classic focus ignores limit).'],
		['Mana focus', makeSlot(132, 5, 10), 60, {}, 'Reduces spell mana cost by 5% to 10% (modern focus; base 5, limit 10; classic focus ignores limit).'],
		['Hate focus', makeSlot(130, -10, -5), 60, {}, 'Modifies spell hate by -10% to -5% (modern focus; base -10, limit -5; classic focus ignores limit).'],
		['Reagent focus', makeSlot(131, 5, 10), 60, {}, 'Chance to save spell reagents: 5% to 10% (modern focus; base 5, limit 10; classic focus ignores limit).'],
		['Fade trigger', makeSlot(373, 42), 60, {}, 'Casts spell #42 on natural expiration or rune/hit-counter depletion.'],
		['Fallback known effect', makeSlot(221, 5, 0, 10, 100), 60, {}, 'Packrat (221): base 5, limit 0, max 10'],
		['Fallback unknown effect', makeSlot(99999, 5, 0, 10, 100), 60, {}, 'Unknown effect (99999): base 5, limit 0, max 10'],
	])('%s', (_label, slot, level, context, expected) => {
		expect(describeSlot(slot, level, context)).toBe(expected);
	});

	it('skips blank (254) and zero-value CHA spacer (10) slots', () => {
		expect(isBlankSlot(makeSlot(254, 0, 0, 0, 100))).toBe(true);
		expect(describeSlot(makeSlot(254, 0, 0, 0, 100), 60)).toBeNull();

		expect(isBlankSlot(makeSlot(10, 0, 0, 0, 100))).toBe(true);
		expect(describeSlot(makeSlot(10, 0, 0, 0, 100), 60)).toBeNull();

		expect(isBlankSlot(makeSlot(10, 0, 0, 0, 0))).toBe(false);
		expect(describeSlot(makeSlot(10, 0, 0, 0, 0), 60)).toBe('Increases CHA by 0.');

		// Real CHA buff is not blank
		expect(isBlankSlot(makeSlot(10, 20, 0, 0, 100))).toBe(false);
		expect(describeSlot(makeSlot(10, 20, 0, 0, 100), 60)).toBe('Increases CHA by 20.');
	});

	it('never throws on arbitrary or unknown effect ids and malformed numbers', () => {
		for (const id of ['-999', '0', '999999', 'not-a-number', '', '4294967295']) {
			expect(() =>
				describeSlot(
					{
						slot: 1,
						effectId: id,
						effectName: '',
						base: 'abc',
						limit: '',
						max: 'NaN',
						formula: '99999',
					},
					60,
				),
			).not.toThrow();
		}
	});
});

describe('describeSpell, beneficiality, and minimum level', () => {
	it('computes minimum level, polarity, duration, and per-slot min-level comparison', () => {
		const row: Record<string, string | null> = {
			goodEffect: '1',
			buffdurationformula: '7',
			buffduration: '60',
			classes1: '255',
			classes2: '14',
			classes6: '24',
			effectid1: '10',
			effect_base_value1: '0',
			effect_limit_value1: '0',
			max1: '0',
			formula1: '100',
			effectid2: '69',
			effect_base_value2: '100',
			effect_limit_value2: '0',
			max2: '300',
			formula2: '102',
			effectid3: '1',
			effect_base_value3: '25',
			effect_limit_value3: '0',
			max3: '0',
			formula3: '100',
			effectid4: '254',
		};

		expect(spellMinimumLevel(row)).toBe(14);
		expect(isBeneficialSpell(row)).toBe(true);
		expect(describeDuration(row, 60, 14)).toBe(
			'Beneficial buff lasting 14 ticks (1m 24s) at level 14, 60 ticks (6m) at level 60.',
		);

		const summary = describeSpell(row, 60);
		expect(summary.beneficial).toBe(true);
		expect(summary.minLevel).toBe(14);
		expect(summary.slots).toEqual([
			{ slot: 2, text: 'Increases max HP by 160.', minLevelText: 'Increases max HP by 114.' },
			{ slot: 3, text: 'Increases AC by 25.', minLevelText: null },
		]);
	});

	it('uses server beneficiality and the raw duration cap for blindness', () => {
		const row = { effectid1: '20', formula1: '100', goodEffect: '2', buffduration: '0', buffdurationformula: '7' };
		expect(describeSpell(row).slots[0].text).toBe('Cures blindness.');
		expect(describeSpell({ ...row, buffduration: '5', buffdurationformula: '0' }).slots[0].text).toBe('Blinds target.');
		expect(describeSpell({ ...row, goodEffect: '0' }).slots[0].text).toBe('Blinds target.');
		expect(describeSpell({ ...row, goodEffect: '1', targettype: '5', effectid2: '27' }).slots[0].text).toBe('Blinds target.');
	});

	it('treats targeted Cancel Magic with goodEffect=1 as detrimental like IsBeneficialSpell', () => {
		const dispel = {
			goodEffect: '1',
			targettype: '5',
			effectid1: '27',
			effect_base_value1: '1',
			formula1: '100',
			buffdurationformula: '0',
			buffduration: '0',
		};
		expect(isBeneficialSpell(dispel)).toBe(false);
		expect(describeDuration(dispel, 60)).toBe('Instant detrimental spell.');
	});
});
