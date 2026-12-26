import type { ContentCondition, ContentItem } from './api-types';
import { classBits, raceBits, deityBits, slotBits, augTypeBits, itemTypes, itemsLayout } from './layouts/items';
import { spellGoodEffects, spellResistTypes, spellTargetTypes, spellSkills } from './layouts/spells';
import { spellEffects } from './layouts/spellEffects';
import { BLANK_SPELL_EFFECT, SPELL_EFFECT_COUNT } from './layouts/spellSlots';

type Options = Record<string, string>;
type Field = { key: string; label: string; column: string; op: ContentCondition['op']; options?: Options };
export type SearchValues = Record<string, string>;
const bits = (list: {value: number; label: string}[]): Options =>
	Object.fromEntries(list.map(({value, label}) => [String(value), label]));
const select = (column: string, label: string, options: Options, op: Field['op'] = 'eq'): Field =>
	({ key: column, column, label, op, options });
const minimum = (column: string, label: string): Field => ({ key: column + 'Min', column, label: 'Min ' + label, op: 'ge' });
const range = (column: string, label: string): Field[] => [
	minimum(column, label), { key: column + 'Max', column, label: 'Max ' + label, op: 'le' },
];
const stats = ['astr','asta','aagi','adex','awis','aint','acha','regen','manaregen','enduranceregen',
	'heroic_str','heroic_sta','heroic_agi','heroic_dex','heroic_wis','heroic_int','heroic_cha',
	'mr','fr','cr','dr','pr','svcorruption','heroic_mr','heroic_fr','heroic_cr','heroic_dr','heroic_pr','heroic_svcorrup',
	'haste','attack','accuracy','avoidance','shielding','spellshield','dotshielding','stunresist','strikethrough',
	'combateffects','damageshield','dsmitigation','healamt','spelldmg','clairvoyance'];
export const statOptions = Object.fromEntries(stats.map(column => [column, itemsLayout.fields[column].label ?? column]));

const itemFields: Field[] = [
	select('classes', 'Usable class', bits(classBits), 'has_bits'),
	select('races', 'Usable race', bits(raceBits), 'has_bits'),
	select('deity', 'Deity restriction', { 0: 'Unrestricted', ...bits(deityBits) }, 'has_bits'),
	select('slots', 'Equipment slot', bits(slotBits), 'has_bits'),
	select('itemtype', 'Item type', itemTypes),
	...range('reqlevel', 'required level'), ...range('reclevel', 'recommended level'),
	minimum('ac', 'AC'), minimum('hp', 'HP'), minimum('mana', 'mana'), minimum('endur', 'endurance'),
	...range('damage', 'damage'), ...range('delay', 'delay (tenths of a second)'),
	...['click','proc','worn','focus'].map(kind => select(kind + 'effect', 'Has ' + kind + ' effect', { 1: 'Yes' }, 'ge')),
	select('augtype', 'Augment type', bits(augTypeBits), 'has_bits'),
	select('nodrop', 'No trade', { 0: 'Yes' }),
	select('loregroup', 'Lore', { 0: 'Yes' }, 'ne'),
	select('magic', 'Magic', { 1: 'Yes' }),
];

const spellFields: Field[] = [
	select('effectid', 'Spell effect', spellEffects, 'any_column'),
	select('targettype', 'Target type', spellTargetTypes),
	select('resisttype', 'Resist type', spellResistTypes),
	select('goodEffect', 'Effect polarity', { ...spellGoodEffects, 1: 'Beneficial (all)' }),
	select('skill', 'Casting skill', spellSkills),
	...range('cast_time', 'cast time (ms)'), ...range('mana', 'mana'),
];

export function searchFields(table: string): Field[] {
	return table === 'items' ? itemFields : table === 'spells_new' ? spellFields : [];
}

export const spellClassOptions = Object.fromEntries(classBits.map((bit, i) => [String(i + 1), bit.label]));
export const maxConditions = 8;

export function searchValues(table: string, raw: string | undefined): SearchValues {
	if (!raw) return {};
	try {
		const parsed = JSON.parse(raw);
		if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) return {};
		const keys = searchFields(table).map(field => field.key);
		keys.push(...(table === 'items' ? ['stat', 'statMin'] : table === 'spells_new' ? ['spellClass', 'levelMin', 'levelMax'] : []));
		return Object.fromEntries(keys.filter(key => typeof parsed[key] === 'string' && parsed[key] !== '').map(key => [key, parsed[key]]));
	} catch {
		return {};
	}
}

export function buildConditions(table: string, values: SearchValues): { conditions: ContentCondition[]; error: string } {
	const conditions: ContentCondition[] = [];
	let error = '';
	const add = (column: string, op: Field['op'], value: string) => {
		if (!/^-?(0|[1-9]\d*)$/.test(value) || !Number.isSafeInteger(Number(value))) {
			error = 'Enter whole numbers for search values.';
			return;
		}
		conditions.push({ column, op, value });
	};
	for (const field of searchFields(table)) {
		const value = values[field.key];
		if (!value) continue;
		if (field.options && !Object.hasOwn(field.options, value)) {
			error = 'Choose a listed search option.';
			continue;
		}
		if (field.column === 'goodEffect' && value === '1') add(field.column, 'ne', '0');
		else add(field.column, field.column === 'deity' && value === '0' ? 'eq' : field.op, value);
	}
	if (table === 'items' && (values.stat || values.statMin)) {
		if (!Object.hasOwn(statOptions, values.stat ?? '') || !values.statMin) error = 'Choose a stat and enter its minimum.';
		else add(values.stat, 'ge', values.statMin);
	}
	if (table === 'spells_new' && (values.spellClass || values.levelMin || values.levelMax)) {
		if (!Object.hasOwn(spellClassOptions, values.spellClass ?? '')) error = 'Choose a spell class for the level range.';
		else {
			const min = values.levelMin || '1';
			const max = values.levelMax || '254';
			if (Number(min) < 1 || Number(max) > 254 || Number(min) > Number(max)) error = 'Choose a spell level range from 1 to 254.';
			add('classes' + values.spellClass, 'ge', min);
			add('classes' + values.spellClass, 'le', max);
		}
	}
	if (conditions.length > maxConditions) error = 'Choose up to eight comparisons. Each range uses up to two.';
	return { conditions, error };
}

export function maskNames(raw: string | null | undefined, list: typeof classBits) {
	if (raw == null || !/^\d+$/.test(raw)) return '—';
	const mask = Number(raw);
	const selected = list.filter(bit => (mask & bit.value) !== 0);
	return selected.length === list.length ? 'All' : selected.map(bit => bit.label).join(', ') || 'None';
}

export function itemClassNames(row: ContentItem) { return maskNames(row.classes, classBits); }
export function itemSlotNames(row: ContentItem) { return maskNames(row.slots, slotBits); }
export function spellClassLevels(row: ContentItem) {
	return classBits.flatMap((bit, i) => {
		const level = Number(row[`classes${i + 1}`]);
		return level >= 1 && level < 255 ? [bit.label + ' ' + level] : [];
	}).join(', ') || '—';
}
export function spellEffectNames(row: ContentItem) {
	const names = new Set<string>();
	for (let slot = 1; slot <= SPELL_EFFECT_COUNT; slot++) {
		const value = row[`effectid${slot}`];
		if (value != null && value !== String(BLANK_SPELL_EFFECT)) names.add(spellEffects[value] ?? '#' + value);
	}
	return [...names].join(', ') || '—';
}
