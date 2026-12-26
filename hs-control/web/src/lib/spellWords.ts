import type { RowValues } from './api-types';
import { spellEffects } from './layouts/spellEffects';
import { spellResistTypes, spellSkills, spellTargetTypes } from './layouts/spells';
import { BLANK_SPELL_EFFECT, usedSpellSlots, type SpellSlot } from './layouts/spellSlots';

export const MIN_PREVIEW_LEVEL = 1;
export const MAX_PREVIEW_LEVEL = 125;
export const DEFAULT_PREVIEW_LEVEL = 60;

export type EffectValue =
	| { kind: 'fixed'; value: number }
	| { kind: 'tick'; base: number; max: number; step: number; text: string }
	| { kind: 'random'; min: number; max: number; text: string }
	| { kind: 'hp'; base: number; text: string }
	| { kind: 'unknown'; formula: number; base: number; max: number; value: number; text: string };

export interface SpellSlotContext {
	isBuff?: boolean;
	teleportZone?: string;
	beneficial?: boolean;
	durationCap?: number;
}

export interface SlotSummary {
	slot: number;
	text: string;
	minLevelText: string | null;
}

export interface SpellSummary {
	beneficial: boolean;
	polarity: string;
	duration: string;
	minLevel: number | null;
	level: number;
	slots: SlotSummary[];
}

function parseIntOr(raw: string | null | undefined, fallback = 0): number {
	if (raw === null || raw === undefined) return fallback;
	const trimmed = raw.trim();
	if (trimmed === '') return fallback;
	const n = Number(trimmed);
	return Number.isFinite(n) ? Math.trunc(n) : fallback;
}

function idiv(a: number, b: number): number {
	return Math.trunc(a / b);
}

export function clampLevel(level: number): number {
	if (!Number.isFinite(level)) return DEFAULT_PREVIEW_LEVEL;
	return Math.max(MIN_PREVIEW_LEVEL, Math.min(MAX_PREVIEW_LEVEL, Math.trunc(level)));
}

/** Matches Mob::CalcSpellEffectValue_formula in zone/spell_effects.cpp. */
export function calcSpellEffectValue(
	formula: number,
	base: number,
	max: number,
	level: number,
): EffectValue {
	const ubase = Math.abs(base);
	// A nonzero max below base makes the server scale downward.
	const updownsign = max < base && max !== 0 ? -1 : 1;

	// The server clamps the signed intermediate result before correcting its sign.
	const clampAndSign = (result: number): number => {
		if (max !== 0) {
			result = updownsign === 1 ? Math.min(result, max) : Math.max(result, max);
		}
		return base < 0 && result > 0 ? -result : result;
	};

	const tickEffect = (step: number): EffectValue => {
		// Elapsed ticks are max(duration - max(remaining - 1, 0), 0) on the server.
		const start = updownsign * ubase;
		const direction = updownsign === 1 ? 'decreases' : 'increases';
		const cap = max === 0 ? '' : `, clamped to a ${updownsign === 1 ? 'maximum' : 'minimum'} of ${max}`;
		const sign = base < 0 ? ', positive results become negative' : '';
		return {
			kind: 'tick',
			base,
			max,
			step,
			text: `depends on ticks remaining: raw value ${start} ${direction} by ${step} per elapsed tick${cap}${sign}; value at zero elapsed ticks ${clampAndSign(start)}`,
		};
	};

	const signedRange = (a: number, b: number): [number, number] => {
		const first = clampAndSign(a);
		const last = clampAndSign(b);
		return [Math.min(first, last), Math.max(first, last)];
	};

	let result: number;
	switch (formula) {
		case 60:
		case 70:
			result = idiv(ubase, 100);
			break;
		case 0:
		case 100:
			result = ubase;
			break;
		case 101:
			result = updownsign * (ubase + idiv(level, 2));
			break;
		case 102:
			result = updownsign * (ubase + level);
			break;
		case 103:
			result = updownsign * (ubase + level * 2);
			break;
		case 104:
			result = updownsign * (ubase + level * 3);
			break;
		case 105:
			result = updownsign * (ubase + level * 4);
			break;
		case 107:
			return tickEffect(1);
		case 108:
			return tickEffect(2);
		case 109:
			result = updownsign * (ubase + idiv(level, 4));
			break;
		case 110:
			result = ubase + idiv(level, 6);
			break;
		case 111:
			result = updownsign * (ubase + 6 * (level - 16));
			break;
		case 112:
			result = updownsign * (ubase + 8 * (level - 24));
			break;
		case 113:
			result = updownsign * (ubase + 10 * (level - 34));
			break;
		case 114:
			result = updownsign * (ubase + 15 * (level - 44));
			break;
		case 115:
			result = ubase + (level > 15 ? 7 * (level - 15) : 0);
			break;
		case 116:
			result = ubase + (level > 24 ? 10 * (level - 24) : 0);
			break;
		case 117:
			result = ubase + (level > 34 ? 13 * (level - 34) : 0);
			break;
		case 118:
			result = ubase + (level > 44 ? 20 * (level - 44) : 0);
			break;
		case 119:
			result = ubase + idiv(level, 8);
			break;
		case 120:
			return tickEffect(5);
		case 121:
			result = ubase + idiv(level, 3);
			break;
		case 122:
			return tickEffect(12);
		case 123: {
			const [lo, hi] = signedRange(ubase, Math.abs(max));
			return {
				kind: 'random',
				min: lo,
				max: hi,
				text: `a random signed value between ${lo} and ${hi}`,
			};
		}
		case 124:
			result = ubase + (level > 50 ? updownsign * (level - 50) : 0);
			break;
		case 125:
			result = ubase + (level > 50 ? updownsign * 2 * (level - 50) : 0);
			break;
		case 126:
			result = ubase + (level > 50 ? updownsign * 3 * (level - 50) : 0);
			break;
		case 127:
			result = ubase + (level > 50 ? updownsign * 4 * (level - 50) : 0);
			break;
		case 128:
			result = ubase + (level > 50 ? updownsign * 5 * (level - 50) : 0);
			break;
		case 129:
			result = ubase + (level > 50 ? updownsign * 10 * (level - 50) : 0);
			break;
		case 130:
			result = ubase + (level > 50 ? updownsign * 15 * (level - 50) : 0);
			break;
		case 131:
			result = ubase + (level > 50 ? updownsign * 20 * (level - 50) : 0);
			break;
		case 132:
			result = ubase + (level > 50 ? updownsign * 25 * (level - 50) : 0);
			break;
		case 137: {
			const [lo, hi] = signedRange(0, ubase);
			return { kind: 'hp', base, text: `scales with missing HP (signed value ${lo} to ${hi})` };
		}
		case 138: {
			const [lo, hi] = signedRange(0, -ubase);
			return { kind: 'hp', base, text: `scales with current HP up to half maximum HP (signed value ${lo} to ${hi})` };
		}
		case 139:
			result = ubase + (level > 30 ? idiv(level - 30, 2) : 0);
			break;
		case 140:
			result = ubase + (level > 30 ? level - 30 : 0);
			break;
		case 141:
			result = ubase + (level > 30 ? idiv(3 * level - 90, 2) : 0);
			break;
		case 142:
			result = ubase + (level > 30 ? 2 * level - 60 : 0);
			break;
		case 143:
			result = ubase + idiv(3 * level, 4);
			break;
		case 144:
			result = ubase + level * 10 + (level - 40) * 20;
			break;
		case 201:
		case 203:
			result = max;
			break;
		default:
			if (formula > 0 && formula < 100) {
				result = ubase + level * formula;
			} else if (formula > 1000 && formula < 1999) {
				return tickEffect(formula - 1000);
			} else if (formula >= 2000 && formula <= 2650) {
				result = ubase * (level * (formula - 2000) + 1);
			} else {
				return {
					kind: 'unknown',
					value: clampAndSign(0),
					formula,
					base,
					max,
					text: `formula ${formula} (base ${base}${max ? `, max ${max}` : ''})`,
				};
			}
			break;
	}

	return { kind: 'fixed', value: clampAndSign(result) };
}

/** Matches CalcBuffDuration_formula in zone/spells.cpp. Returns ticks, or -1 (permanent), -4 (aura). */
export function calcBuffDuration(level: number, formula: number, durationCap: number): number {
	let temp: number;
	switch (formula) {
		case 1:
			temp = level > 3 ? idiv(level, 2) : 1;
			break;
		case 2:
			temp = level > 3 ? idiv(level, 2) + 5 : 6;
			break;
		case 3:
			temp = 30 * level;
			break;
		case 4:
			temp = 50;
			break;
		case 5:
			temp = 2;
			break;
		case 6:
			temp = idiv(level, 2) + 2;
			break;
		case 7:
			temp = level;
			break;
		case 8:
			temp = level + 10;
			break;
		case 9:
			temp = 2 * level + 10;
			break;
		case 10:
			temp = 3 * level + 10;
			break;
		case 11:
			temp = 30 * (level + 3);
			break;
		case 12:
			temp = level > 7 ? idiv(level, 4) : 1;
			break;
		case 13:
			temp = 4 * level + 10;
			break;
		case 14:
			temp = 5 * (level + 2);
			break;
		case 15:
			temp = 10 * (level + 10);
			break;
		case 50:
			return -1;
		case 51:
			return -4;
		default:
			if (formula < 200) return 0;
			temp = formula;
			break;
	}

	if (durationCap !== 0 && durationCap < temp) {
		temp = durationCap;
	}
	return temp;
}

export function formatTicks(ticks: number): string {
	if (ticks === -1) return 'permanent (until cancelled or dispelled)';
	if (ticks === -4) return 'permanent while in aura range';
	if (ticks <= 0) return 'instant';
	const totalSec = ticks * 6;
	const hours = Math.floor(totalSec / 3600);
	const mins = Math.floor((totalSec % 3600) / 60);
	const secs = totalSec % 60;
	const parts: string[] = [];
	if (hours > 0) parts.push(`${hours}h`);
	if (mins > 0) parts.push(`${mins}m`);
	if (secs > 0) parts.push(`${secs}s`);
	const unit = ticks === 1 ? 'tick' : 'ticks';
	return `${ticks} ${unit} (${parts.join(' ')})`;
}

/** Blank slots (254) and CHA spacers (10 with zero base and formula 100) are skipped. */
export function isBlankSlot(slot: SpellSlot): boolean {
	const raw = slot.effectId.trim();
	if (raw === '') return true;
	const id = Number(raw);
	if (!Number.isInteger(id)) return false;
	if (id === BLANK_SPELL_EFFECT) return true;
	if (id === 10) {
		const base = parseIntOr(slot.base, 0);
		const formula = parseIntOr(slot.formula, 100);
		if (base === 0 && formula === 100) {
			return true;
		}
	}
	return false;
}

/** Lowest playable class level (classes1..classes16), or null if no player class can cast it. */
export function spellMinimumLevel(row: RowValues): number | null {
	let min = 255;
	for (let i = 1; i <= 16; i++) {
		const lvl = parseIntOr(row[`classes${i}`], 255);
		if (lvl >= MIN_PREVIEW_LEVEL && lvl <= 250 && lvl < min) {
			min = lvl;
		}
	}
	return min < 255 ? min : null;
}

function hasEffectId(row: RowValues, targetId: number): boolean {
	for (let i = 1; i <= 12; i++) {
		if (parseIntOr(row[`effectid${i}`], BLANK_SPELL_EFFECT) === targetId) return true;
	}
	return false;
}

/** Matches IsBeneficialSpell in common/spdat.cpp. */
export function isBeneficialSpell(row: RowValues): boolean {
	const goodEffect = parseIntOr(row.goodEffect, 0);
	const targetType = parseIntOr(row.targettype, 0);

	if (goodEffect === 1) {
		if (targetType !== 6 && targetType !== 14 && hasEffectId(row, 27)) {
			return false;
		}
		if (targetType === 5 || targetType === 8 || targetType === 9 || targetType === 10 || targetType === 14) {
			const sai = parseIntOr(row.SpellAffectIndex, 0);
			const resist = parseIntOr(row.resisttype, 0);
			const slot1 = parseIntOr(row.effectid1, BLANK_SPELL_EFFECT);
			if (resist === 1) {
				if (slot1 !== 323 && (sai === 12 || sai === 14 || sai === 27 || sai === 43)) {
					return false;
				}
			} else {
				const skill = parseIntOr(row.skill, 0);
				if (
					(sai === 12 && hasEffectId(row, 86)) ||
					(sai === 43 && hasEffectId(row, 73)) ||
					(sai === 14 && skill === 18 && !hasEffectId(row, 75))
				) {
					return false;
				}
			}
		}
	}

	const isGroup = targetType === 3 || targetType === 40 || targetType === 41;
	return goodEffect !== 0 || isGroup;
}

export function describePolarity(row: RowValues): string {
	const goodEffect = parseIntOr(row.goodEffect, 0);
	if (goodEffect === 2) return 'Beneficial (group only)';
	return isBeneficialSpell(row) ? 'Beneficial' : 'Detrimental';
}

export function describeDuration(row: RowValues, level: number, minLevel?: number | null): string {
	const lvl = clampLevel(level);
	const formula = parseIntOr(row.buffdurationformula, 0);
	const cap = parseIntOr(row.buffduration, 0);
	const polarity = describePolarity(row).toLowerCase();
	const ticks = calcBuffDuration(lvl, formula, cap);

	if (ticks === 0) {
		return `Instant ${polarity} spell.`;
	}
	if (ticks === -1) {
		return `Permanent ${polarity} buff (until cancelled or dispelled).`;
	}
	if (ticks === -4) {
		return `Permanent ${polarity} aura while in range.`;
	}

	const capFirst = polarity.charAt(0).toUpperCase() + polarity.slice(1);
	if (minLevel !== null && minLevel !== undefined && minLevel !== lvl) {
		const minTicks = calcBuffDuration(clampLevel(minLevel), formula, cap);
		if (minTicks !== ticks) {
			return `${capFirst} buff lasting ${formatTicks(minTicks)} at level ${minLevel}, ${formatTicks(ticks)} at level ${lvl}.`;
		}
	}
	return `${capFirst} buff lasting ${formatTicks(ticks)} at level ${lvl}.`;
}

function plural(n: number, singular: string, pluralForm = `${singular}s`): string {
	return Math.abs(n) === 1 ? singular : pluralForm;
}

function formatMs(ms: number): string {
	const abs = Math.abs(ms);
	if (abs >= 1000 && abs % 1000 === 0) return `${abs / 1000}s`;
	if (abs >= 1000) return `${(abs / 1000).toFixed(1)}s`;
	return `${abs}ms`;
}

function formatPctRange(base: number, limit: number): string {
	if (limit !== 0 && limit !== base) {
		return `${Math.min(base, limit)}% to ${Math.max(base, limit)}%`;
	}
	return `${base}%`;
}

function formatModernFocus(base: number, limit: number): string {
	return `${formatPctRange(base, limit)} (modern focus; base ${base}, limit ${limit}; classic focus ignores limit)`;
}

function skillLabel(limit: number): string {
	if (limit < 0) return 'all melee skills';
	const key = String(limit);
	return Object.hasOwn(spellSkills, key) ? spellSkills[key] : `skill #${limit}`;
}

function effectLabel(id: number): string {
	const key = String(id);
	return Object.hasOwn(spellEffects, key) ? spellEffects[key] : 'Unknown effect';
}

function resistLabel(id: number): string {
	const key = String(id);
	return Object.hasOwn(spellResistTypes, key) ? spellResistTypes[key] : `resist #${id}`;
}

function targetLabel(id: number): string {
	const key = String(id);
	return Object.hasOwn(spellTargetTypes, key) ? spellTargetTypes[key] : `target #${id}`;
}

function statDelta(label: string, ev: EffectValue, suffix = ''): string {
	if (ev.kind === 'fixed') {
		const verb = ev.value < 0 ? 'Decreases' : 'Increases';
		return `${verb} ${label} by ${Math.abs(ev.value)}${suffix}.`;
	}
	return `Changes ${label} (${ev.text})${suffix}.`;
}

function signedVerb(
	ev: EffectValue,
	posVerb: string,
	negVerb: string,
	unit: string,
	tail = '',
): string {
	if (ev.kind === 'fixed') {
		const verb = ev.value < 0 ? negVerb : posVerb;
		return `${verb} ${Math.abs(ev.value)}${unit}${tail}.`;
	}
	return `${posVerb} or ${negVerb.toLowerCase()}${unit} (${ev.text})${tail}.`;
}

/** One plain sentence describing a spell effect slot at the given caster level, or null for blank slots. */
export function describeSlot(
	slot: SpellSlot,
	level: number,
	context: SpellSlotContext = {},
): string | null {
	if (isBlankSlot(slot)) return null;

	const lvl = clampLevel(level);
	const id = parseIntOr(slot.effectId, -1);
	const base = parseIntOr(slot.base, 0);
	const limit = parseIntOr(slot.limit, 0);
	const max = parseIntOr(slot.max, 0);
	const formula = parseIntOr(slot.formula, 100);
	const ev = calcSpellEffectValue(formula, base, max, lvl);
	const rawFields = `${effectLabel(id)} (${slot.effectId.trim()}): base ${base}, limit ${limit}, max ${max}`;
	const formulaFields = `${rawFields}, formula ${formula}`;
	// These effects use the formula field as a stack size or slot index.
	if (ev.kind === 'unknown' && ![32, 109, 148, 149].includes(id)) {
		return `${formulaFields} (unrecognized formula).`;
	}
	const perTick = context.isBuff ? ' per tick' : '';
	const zone = context.teleportZone?.trim() ?? '';

	switch (id) {
		// HP direct & over time
		case 0: {
			const restrict = limit > 0 ? ` (target restriction ${limit})` : '';
			if (ev.kind === 'fixed') {
				if (ev.value < 0) return `Deals ${Math.abs(ev.value)} damage${perTick}${restrict}.`;
				return `${context.isBuff ? 'Restores' : 'Heals for'} ${ev.value} HP${perTick}${restrict}.`;
			}
			return `Changes HP (${ev.text})${perTick}${restrict}.`;
		}
		case 79: {
			const restrict = limit > 0 ? ` (target restriction ${limit})` : '';
			if (ev.kind === 'fixed') {
				if (ev.value < 0) return `Deals ${Math.abs(ev.value)} damage immediately${restrict}.`;
				return `Heals for ${ev.value} HP immediately${restrict}.`;
			}
			return `Changes HP immediately (${ev.text})${restrict}.`;
		}
		case 100:
			return ev.kind === 'fixed'
				? `Heals for ${ev.value} HP per tick.`
				: `Heals over time (${ev.text}) per tick.`;
		case 101:
			return ev.kind === 'fixed' ? `Completely heals target (up to ${7500 * ev.value} HP).` : formulaFields;
		case 147: {
			const cap = max !== 0 ? ` (up to ${Math.abs(max)} HP)` : '';
			if (base < 0) return `Deals ${Math.abs(base)}% of max HP as damage${cap}.`;
			return `Heals for ${base}% of max HP${cap}.`;
		}
		case 334:
			if (ev.kind === 'fixed') {
				return ev.value < 0
					? `Deals ${Math.abs(ev.value)} bard AE damage per tick while target is stationary.`
					: `Heals for ${ev.value} HP per tick (bard AE).`;
			}
			return `Bard AE HP change per tick (${ev.text}).`;

		// AC & ATK
		case 1:
			return statDelta('AC', ev);
		case 416:
			return statDelta('AC (v2)', ev);
		case 2:
			return statDelta('ATK', ev);

		// Movement
		case 3:
			if (ev.kind === 'fixed') {
				return ev.value < 0
					? `Decreases movement speed by ${Math.abs(ev.value)}% (snare).`
					: `Increases movement speed by ${ev.value}%.`;
			}
			return `Changes movement speed (${ev.text}).`;
		case 271:
			return statDelta('base movement speed', ev, '%');
		case 290:
			return statDelta('run speed cap', ev);

		// Stats
		case 4:
			return statDelta('STR', ev);
		case 5:
			return statDelta('DEX', ev);
		case 6:
			return statDelta('AGI', ev);
		case 7:
			return statDelta('STA', ev);
		case 8:
			return statDelta('INT', ev);
		case 9:
			return statDelta('WIS', ev);
		case 10:
			return statDelta('CHA', ev);
		case 159:
			return statDelta('all stats', ev);

		// Resists
		case 46:
			return statDelta('Fire resist', ev);
		case 47:
			return statDelta('Cold resist', ev);
		case 48:
			return statDelta('Poison resist', ev);
		case 49:
			return statDelta('Disease resist', ev);
		case 50:
			return statDelta('Magic resist', ev);
		case 111:
			return statDelta('Magic, Fire, Cold, Poison and Disease resists', ev);
		case 370:
			return statDelta('Corruption resist', ev);

		// Mana & Endurance
		case 15:
			return signedVerb(ev, 'Restores', 'Drains', ' mana', perTick);
		case 97:
			return statDelta('max mana', ev);
		case 358:
			return signedVerb(ev, 'Restores', 'Drains', ' mana', ' immediately');
		case 417:
			return statDelta('mana regeneration (v2)', ev, ' per tick');
		case 189:
			return signedVerb(ev, 'Restores', 'Drains', ' endurance', perTick);
		case 190:
			return statDelta('max endurance', ev);
		case 198:
			return signedVerb(ev, 'Restores', 'Drains', ' endurance', ' immediately');
		case 24:
			return statDelta('stamina / endurance upkeep reduction', ev);

		// Haste / Slow
		case 11:
			if (ev.kind === 'fixed') {
				if (ev.value > 100) return `Increases attack speed by ${ev.value - 100}% (haste).`;
				if (ev.value < 100) return `Decreases attack speed by ${100 - ev.value}% (slow).`;
				return 'Sets attack speed modifier to 100% (no change).';
			}
			return `Modifies attack speed (${ev.text}).`;
		case 98:
			if (ev.kind === 'fixed') {
				if (ev.value > 100) return `Increases attack speed (v2) by ${ev.value - 100}% (stacks with haste).`;
				if (ev.value < 100) return `Decreases attack speed (v2) by ${100 - ev.value}% (slow).`;
				return 'Sets attack speed (v2) modifier to 100% (no change).';
			}
			return `Modifies attack speed v2 (${ev.text}).`;
		case 119:
			if (ev.kind === 'fixed') {
				return ev.value < 0
					? `Decreases attack speed (v3) by ${Math.abs(ev.value)}% (slow).`
					: `Increases attack speed (overhaste) by ${ev.value}%.`;
			}
			return `Modifies overhaste (${ev.text}).`;
		case 371:
			return ev.kind === 'fixed' ? `Decreases attack speed by ${Math.abs(ev.value)}% (stackable slow).` : formulaFields;

		// Invisibility & vision & utility
		case 12:
			return ev.kind === 'fixed' ? `Grants invisibility (level ${ev.value}).` : formulaFields;
		case 28:
			return ev.kind === 'fixed' ? `Grants invisibility versus undead (level ${ev.value}).` : formulaFields;
		case 29:
			return ev.kind === 'fixed' ? `Grants invisibility versus animals (level ${ev.value}).` : formulaFields;
		case 314:
			return ev.kind === 'fixed' ? `Grants fixed-duration invisibility (level ${ev.value}).` : formulaFields;
		case 315:
			return ev.kind === 'fixed' ? `Grants fixed-duration invisibility versus undead (level ${ev.value}).` : formulaFields;
		case 316:
			return ev.kind === 'fixed' ? `Grants fixed-duration invisibility versus animals (level ${ev.value}).` : formulaFields;
		case 13:
			return ev.kind === 'fixed' ? `Grants see invisible (level ${ev.value}).` : formulaFields;
		case 14:
			return 'Grants water breathing.';
		case 57:
			return 'Grants levitation.';
		case 65:
			return 'Grants infravision.';
		case 66:
			return 'Grants ultravision.';
		case 40:
			return 'Grants invulnerability (cannot attack or cast).';

		// Crowd control
		case 21: {
			const cap = max > 0 ? ` (up to level ${max})` : '';
			return ev.kind === 'fixed'
				? `Stuns target for ${formatMs(ev.value)}${cap}.`
				: `Stuns target (${ev.text})${cap}.`;
		}
		case 64: {
			const cap = max > 0 ? ` (up to level ${max})` : '';
			return ev.kind === 'fixed' ? `Spins and stuns target for ${formatMs(ev.value)}${cap}.` : formulaFields;
		}
		case 22:
			return `Charms target${max > 0 ? ` up to level ${max}` : ''}.`;
		case 23:
			return `Fears target${max > 0 ? ` up to level ${max}` : ''}.`;
		case 31:
			return `Mesmerizes target${max > 0 ? ` up to level ${max}` : ''}.`;
		case 99:
			return 'Roots target in place.';
		case 18:
			return 'Lull (18): no standalone aggro-radius modification.';
		case 20:
			return context.beneficial && context.durationCap === 0
				? 'Cures blindness.'
				: 'Blinds target.';
		case 63:
			return ev.kind === 'fixed' ? `Gives ${ev.value}% base chance to wipe target's hate list (memory blur).` : formulaFields;
		case 74:
			return `Feigns death (${base}% base chance).`;
		case 86:
			return `Reduces NPC assist radius${max > 0 ? ` (up to level ${max})` : ''}.`;
		case 96:
			return 'Silences target (prevents spell casting).';

		// Dispel & cures
		case 27:
			return ev.kind === 'fixed' ? `Dispels magic effects (level modifier ${ev.value}).` : formulaFields;
		case 154: {
			const pct = base % 10 === 0 ? String(base / 10) : (base / 10).toFixed(1);
			return `Attempts to dispel one detrimental effect (${pct}% chance per eligible buff).`;
		}
		case 209: {
			const pct = base % 10 === 0 ? String(base / 10) : (base / 10).toFixed(1);
			return `Attempts to dispel one beneficial effect (${pct}% chance per eligible buff).`;
		}
		case 291:
			return `Removes eligible detrimental effects from the first ${base} buff slots, excluding charm, fear, resurrection and revival sickness.`;
		case 35:
			return signedVerb(ev, 'Applies', 'Cures', ` disease ${ev.kind === 'fixed' ? plural(ev.value, 'counter') : 'counters'}`);
		case 36:
			return signedVerb(ev, 'Applies', 'Cures', ` poison ${ev.kind === 'fixed' ? plural(ev.value, 'counter') : 'counters'}`);
		case 116:
			return signedVerb(ev, 'Applies', 'Cures', ` curse ${ev.kind === 'fixed' ? plural(ev.value, 'counter') : 'counters'}`);
		case 369:
			return signedVerb(ev, 'Applies', 'Cures', ` corruption ${ev.kind === 'fixed' ? plural(ev.value, 'counter') : 'counters'}`);

		// Summons
		case 32:
		case 109:
			return `Summons item #${base} (requested stack size ${formula}, if stackable).`;
		case 33:
			return `Summons a pet${zone ? ` (${zone})` : ''}.`;
		case 71:
			return `Summons an undead pet${zone ? ` (${zone})` : ''}.`;
		case 106:
			return `Summons a warder pet${zone ? ` (${zone})` : ''}.`;
		case 108:
			return `Summons a familiar${zone ? ` (${zone})` : ''}.`;
		case 113:
			return `Summons a mount${zone ? ` (${zone})` : ''}.`;
		case 152:
			return `Summons ${base} temporary ${plural(base, 'pet')}${max > 0 ? ` for ${max}s` : ''}${zone ? ` (${zone})` : ''}.`;
		case 82:
			return "Summons target player to the caster's location.";
		case 91:
			return ev.kind === 'fixed' ? `Summons target's corpse in the same zone (up to level ${ev.value}).` : formulaFields;
		case 388:
			return "Summons all of target's corpses to the current zone.";

		// Teleport / Bind / Gate
		case 25:
			return `Binds target's recall point${base > 1 ? ` (slot ${base})` : ''}.`;
		case 26:
			return ev.kind === 'fixed' ? `Returns target to bind point ${limit - 1} (${ev.value}% chance).` : formulaFields;
		case 83:
		case 145:
			return `Teleports target to ${zone && zone !== 'same' ? zone : 'destination in the same zone'}.`;
		case 88:
			return `Evacuates group to ${zone && zone !== 'same' ? zone : 'safe point in the same zone'}.`;
		case 104:
			return `Offers to translocate target to ${zone && zone !== 'same' ? zone : 'their bind point'}.`;
		case 309:
			return "Teleports target to the caster's bind point.";
		case 322:
			return 'Returns caster to their home city.';

		// Illusion
		case 58:
			if (base === -1) return "Changes target's gender illusion.";
			return `Changes appearance to race #${base}${limit > 0 ? ` (texture ${limit})` : ''}.`;
		case 156:
			return "Copies the target's appearance.";

		// Damage shields & reverse DS
		case 59:
			if (ev.kind === 'fixed') {
				return ev.value < 0
					? `Deals ${Math.abs(ev.value)} damage to melee attackers (damage shield).`
					: `Heals melee attackers for ${ev.value} HP (positive damage shield).`;
			}
			return `Damage shield (${ev.text}).`;
		case 121:
			return ev.kind === 'fixed'
				? `Reverse damage shield of ${ev.value} per melee hit.`
				: `Reverse damage shield (${ev.text}).`;
		case 157:
			return ev.kind === 'fixed' && ev.value < 0
				? `Deals ${Math.abs(ev.value)} damage to casters of incoming spells (spell damage shield).`
				: formulaFields;

		// Runes & absorb
		case 55:
			return ev.kind === 'fixed'
				? `Absorbs up to ${ev.value} melee damage (rune).`
				: `Absorbs melee damage (${ev.text}).`;
		case 78:
			return ev.kind === 'fixed'
				? `Absorbs up to ${ev.value} spell damage (magic rune).`
				: `Absorbs spell damage (${ev.text}).`;
		case 161: {
			const perHit = limit > 0 ? ` (up to ${limit} per hit)` : '';
			const total = max > 0 ? `, up to ${max} total` : '';
			return ev.kind === 'fixed' ? `Mitigates ${ev.value}% of incoming spell damage${perHit}${total}.` : formulaFields;
		}
		case 162: {
			const perHit = limit > 0 ? ` (up to ${limit} per hit)` : '';
			const total = max > 0 ? `, up to ${max} total` : '';
			return ev.kind === 'fixed' ? `Mitigates ${ev.value}% of incoming melee damage${perHit}${total}.` : formulaFields;
		}
		case 163:
			return ev.kind === 'fixed' ? `Absorbs ${ev.value} melee or spell ${plural(ev.value, 'hit')}${max > 0 ? ` (up to ${max} damage)` : ''}.` : formulaFields;
		case 329:
			return ev.kind === 'fixed' ? `Absorbs ${ev.value}% of incoming damage using mana.` : formulaFields;
		case 450: {
			const perTickCap = limit > 0 ? ` (up to ${limit} per tick)` : '';
			const total = max > 0 ? `, up to ${max} total` : '';
			return ev.kind === 'fixed' ? `Mitigates ${ev.value}% of incoming DoT damage${perTickCap}${total}.` : formulaFields;
		}

		// Procs
		case 85:
		case 419: {
			const mod = limit !== 0 ? ` (${limit > 0 ? '+' : ''}${limit}% proc rate mod)` : '';
			return `Adds melee weapon proc: spell #${base}${mod}.`;
		}
		case 201: {
			const mod = limit !== 0 ? ` (${limit > 0 ? '+' : ''}${limit}% proc rate mod)` : '';
			return `Adds ranged proc: spell #${base}${mod}.`;
		}
		case 323: {
			const mod = limit !== 0 ? ` (${limit > 0 ? '+' : ''}${limit}% proc rate mod)` : '';
			return `Adds defensive proc: spell #${base}${mod}.`;
		}
		case 383:
			return `Adds sympathetic spell proc: spell #${limit} (rate mod ${base}).`;
		case 200:
			return statDelta('weapon proc chance', ev, '%');

		// Focus effects
		case 124:
		case 461:
			return `Increases spell damage by ${formatModernFocus(base, limit)}.`;
		case 125:
			return `Increases healing by ${formatModernFocus(base, limit)}.`;
		case 126:
			return `Reduces target spell resist rate by ${formatPctRange(base, limit)}.`;
		case 127:
			return `Reduces spell cast time by ${base}%.`;
		case 128:
			return `Increases spell duration by ${base}%.`;
		case 129:
			return `Increases spell range by ${base}%.`;
		case 130:
			return `Modifies spell hate by ${formatModernFocus(base, limit)}.`;
		case 131:
			return `Chance to save spell reagents: ${formatModernFocus(base, limit)}.`;
		case 132:
			return `Reduces spell mana cost by ${formatModernFocus(base, limit)}.`;
		case 286:
		case 462:
			return `Adds ${base} flat spell damage.`;
		case 287:
			return `Increases spell duration by ${base} ${plural(base, 'tick')}.`;
		case 296:
			return `Increases incoming spell damage taken by ${formatPctRange(base, limit)}.`;
		case 310:
			return `Reduces spell reuse time by ${idiv(base, 1000)}s.`;
		case 392:
			return `Adds ${base} flat healing.`;
		case 399:
			return `Gives ${base}% chance to twincast matching spells.`;

		// Focus limits
		case 134:
			return `Focus limit: max spell level ${base}${limit > 0 ? ` (-${limit}% effectiveness per level over)` : ''}.`;
		case 135:
			return `Focus limit: ${base < 0 ? 'excludes' : 'only'} ${resistLabel(Math.abs(base))} resist spells.`;
		case 136:
			return `Focus limit: ${base < 0 ? 'excludes' : 'only'} ${targetLabel(Math.abs(base))} target spells.`;
		case 137: {
			const eid = Math.abs(base);
			return `Focus limit: ${base < 0 ? 'excludes' : 'only'} spells with ${effectLabel(eid)} (${eid}).`;
		}
		case 138:
			return `Focus limit: only ${base === 1 ? 'beneficial' : 'detrimental'} spells.`;
		case 139:
			return `Focus limit: ${base < 0 ? 'excludes' : 'only'} spell #${Math.abs(base)}.`;
		case 140:
			return `Focus limit: minimum duration ${base} ${plural(base, 'tick')}.`;
		case 141:
			return `Focus limit: ${base === 1 ? 'instant spells only' : 'excludes instant spells'}.`;
		case 142:
			return `Focus limit: min spell level ${base}.`;
		case 143:
			return `Focus limit: min cast time ${formatMs(base)}.`;
		case 144:
			return `Focus limit: max cast time ${formatMs(base)}.`;
		case 311:
			return `Focus limit: ${base === 1 ? 'requires both combat-skill and combat-proc classification' : 'excludes combat skills and procs'}.`;
		case 348:
			return `Focus limit: min mana cost ${base}.`;
		case 385:
			return `Focus limit: ${base < 0 ? 'excludes' : 'only'} spell group #${Math.abs(base)}.`;
		case 391:
			return `Focus limit: max mana cost ${base}.`;

		// Skill damage mods
		case 185:
		case 459:
			return statDelta(`${skillLabel(limit)} damage`, ev, '%');
		case 186:
			return statDelta(`${skillLabel(limit)} minimum damage`, ev, '%');
		case 197:
			return statDelta(`${skillLabel(limit)} damage taken`, ev, '%');
		case 220:
		case 418:
			return statDelta(`flat ${skillLabel(limit)} damage`, ev);

		// Crit
		case 169:
			return statDelta(`${skillLabel(limit)} critical hit chance`, ev, '%');
		case 170:
			return statDelta('spell critical hit chance', ev, '%');
		case 171:
			return statDelta('crippling blow chance', ev, '%');
		case 273:
			return statDelta('DoT critical chance', ev, '%');
		case 274:
			return statDelta('critical heal chance', ev, '%');
		case 294: {
			const dmg = limit !== 0 ? ` and crit damage by ${limit}%` : '';
			return ev.kind === 'fixed'
				? `${ev.value < 0 ? 'Decreases' : 'Increases'} spell critical chance by ${Math.abs(ev.value)}%${dmg}.`
				: `Changes spell critical chance (${ev.text})${dmg}.`;
		}

		// Avoidance & melee combat
		case 168:
			return statDelta('incoming melee damage', ev, '%');
		case 172:
			return statDelta('melee avoidance chance', ev, '%');
		case 173:
			return statDelta('riposte chance', ev, '%');
		case 174:
			return statDelta('dodge chance', ev, '%');
		case 175:
			return statDelta('parry chance', ev, '%');
		case 177:
			return statDelta('double attack chance', ev, '%');
		case 178:
			return ev.kind === 'fixed' ? `Heals caster for ${ev.value}% of melee damage dealt.` : formulaFields;
		case 184:
			return statDelta(`${skillLabel(limit)} hit chance`, ev, '%');
		case 188:
			return statDelta('block chance', ev, '%');
		case 216:
			return statDelta('melee accuracy rating', ev);
		case 279:
			return statDelta('flurry chance', ev, '%');
		case 364:
			return statDelta('triple attack chance', ev, '%');

		// Hate & defensive misc
		case 92:
			return signedVerb(ev, 'Adds', 'Reduces', ' hate', ' immediately');
		case 114:
			return statDelta('hate generation', ev, '%');
		case 192:
			return signedVerb(ev, 'Adds', 'Reduces', ' hate', perTick);
		case 150: {
			const kind = base === 2 ? 'full' : base === 1 ? 'partial' : `type ${base}`;
			return `Attempts to save target from death (${kind} heal).`;
		}
		case 158:
			return ev.kind === 'fixed' ? `Gives ${ev.value}% chance to reflect detrimental spells.` : formulaFields;

		// Resurrection
		case 81:
			return `Resurrects target player corpse restoring ${base}% of lost experience.`;
		case 332:
			return 'Summons target player to their corpse (0% experience).';
		case 338:
			return "Summons and resurrects all of target's corpses.";

		// Stacking block / overwrite
		case 148: {
			const targetSlot = formula - 200;
			return `Blocks new beneficial buffs with ${effectLabel(base)} (${base}) in slot ${targetSlot} if value is below ${max}.`;
		}
		case 149: {
			const targetSlot = formula - 200;
			return `Overwrites existing buffs with ${effectLabel(base)} (${base}) in slot ${targetSlot} if value is below ${max}.`;
		}

		// Triggers
		case 289:
			return `Casts spell #${base} when this buff fades naturally.`;
		case 333:
			return `Casts spell #${base} when the rune fades.`;
		case 339:
			return `Gives ${base}% chance to cast spell #${limit} when casting a matching spell.`;
		case 340:
			return `Gives ${base}% chance to trigger spell #${limit}.`;
		case 373:
			return `Casts spell #${base} on natural expiration or rune/hit-counter depletion.`;
		case 374:
			return `Gives ${base}% chance to also cast spell #${limit}.`;
		case 475:
			return `Gives ${base}% chance to trigger spell #${limit} (non-item casts only).`;

		// Max HP
		case 69:
			return statDelta('max HP', ev);
		case 214: {
			if (ev.kind === 'fixed') {
				const pct = ev.value % 100 === 0 ? String(Math.abs(ev.value) / 100) : (Math.abs(ev.value) / 100).toFixed(2);
				return `${ev.value < 0 ? 'Decreases' : 'Increases'} max HP by ${pct}%.`;
			}
			return `Changes max HP percentage (${ev.text}).`;
		}

		// Generic honest fallback for remaining and unknown effects
		default: {
			return ev.kind === 'fixed' ? rawFields : formulaFields;
		}
	}
}

export function describeSpell(row: RowValues, level = DEFAULT_PREVIEW_LEVEL): SpellSummary {
	const lvl = clampLevel(level);
	const minLevel = spellMinimumLevel(row);
	const formula = parseIntOr(row.buffdurationformula, 0);
	const cap = parseIntOr(row.buffduration, 0);
	const isBuff = calcBuffDuration(lvl, formula, cap) !== 0;
	const context: SpellSlotContext = {
		isBuff,
		teleportZone: row.teleport_zone ?? '',
		beneficial: isBeneficialSpell(row),
		durationCap: cap,
	};

	const slots: SlotSummary[] = [];
	for (const s of usedSpellSlots(row)) {
		const text = describeSlot(s, lvl, context);
		if (text === null) continue;
		let minLevelText: string | null = null;
		if (minLevel !== null && minLevel !== lvl) {
			const minIsBuff = calcBuffDuration(minLevel, formula, cap) !== 0;
			const atMin = describeSlot(s, minLevel, { ...context, isBuff: minIsBuff });
			if (atMin !== null && atMin !== text) {
				minLevelText = atMin;
			}
		}
		slots.push({ slot: s.slot, text, minLevelText });
	}

	return {
		beneficial: isBeneficialSpell(row),
		polarity: describePolarity(row),
		duration: describeDuration(row, lvl, minLevel),
		minLevel,
		level: lvl,
		slots,
	};
}
