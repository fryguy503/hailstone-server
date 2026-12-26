import { describe, expect, it } from 'vitest';
import { buildConditions, searchValues, itemClassNames, itemSlotNames, spellClassLevels, spellEffectNames, searchFields } from './contentSearch';

describe('content property search', () => {
	it('combines class and race bits with item bounds, effects and inverted flags', () => {
		expect(buildConditions('items', {
			classes: '1', races: '2', slots: '8192', reqlevelMax: '50',
			acMin: '20', clickeffect: '1', nodrop: '0', loregroup: '0',
		})).toEqual({ error: '', conditions: [
			{ column: 'classes', op: 'has_bits', value: '1' },
			{ column: 'races', op: 'has_bits', value: '2' },
			{ column: 'slots', op: 'has_bits', value: '8192' },
			{ column: 'reqlevel', op: 'le', value: '50' },
			{ column: 'ac', op: 'ge', value: '20' },
			{ column: 'clickeffect', op: 'ge', value: '1' },
			{ column: 'nodrop', op: 'eq', value: '0' },
			{ column: 'loregroup', op: 'ne', value: '0' },
		] });
	});
	it('supports a selected stat and unrestricted deity', () => {
		expect(buildConditions('items', { deity: '0', stat: 'heroic_str', statMin: '10' }).conditions).toEqual([
			{ column: 'deity', op: 'eq', value: '0' }, { column: 'heroic_str', op: 'ge', value: '10' },
		]);
	});
	it('uses playable class levels and any effect slot, including effect zero', () => {
		expect(buildConditions('spells_new', { spellClass: '12', levelMax: '50', effectid: '0', goodEffect: '1' })).toEqual({
			error: '', conditions: [
				{ column: 'effectid', op: 'any_column', value: '0' },
				{ column: 'goodEffect', op: 'ne', value: '0' },
				{ column: 'classes12', op: 'ge', value: '1' },
				{ column: 'classes12', op: 'le', value: '50' },
			],
		});
		expect(buildConditions('spells_new', { spellClass: '1' }).conditions[1].value).toBe('254');
	});
	it('rejects invalid choices, unsafe numbers and excessive comparisons', () => {
		const invalid: Record<string, string>[] = [{ acMin: '0 OR 1=1' }, { classes: '65535' }, { stat: 'id', statMin: '2' }];
		for (const values of invalid) {
			expect(buildConditions('items', values).error).not.toBe('');
		}
		expect(buildConditions('spells_new', { levelMax: '50' }).error).not.toBe('');
		expect(buildConditions('spells_new', { spellClass: '1', levelMax: '255' }).error).not.toBe('');
		expect(buildConditions('items', Object.fromEntries(searchFields('items').slice(0, 9)
			.map(field => [field.key, field.options ? Object.keys(field.options)[0] : '1']))).error).toContain('eight');
	});
	it('restores address state and keeps zero options', () => {
		const values = { spellClass: '1', levelMax: '30', effectid: '0' };
		expect(searchValues('spells_new', JSON.stringify({ ...values, unknown: '1' }))).toEqual(values);
		expect(searchValues('items', '{')).toEqual({});
	});
	it('renders masks and spell levels and ignores blank effect slots', () => {
		expect(itemClassNames({ key: {}, classes: '65535' })).toBe('All');
		expect(itemClassNames({ key: {}, classes: '0' })).toBe('None');
		expect(itemSlotNames({ key: {}, slots: '8192' })).toBe('Primary');
		expect(spellClassLevels({ key: {}, classes1: '10', classes2: '255', classes3: '0' })).toBe('Warrior 10');
		expect(spellEffectNames({ key: {}, effectid1: '254', effectid12: '11', effectid2: '0' })).toBe('Current HP, Attack Speed');
	});
});
