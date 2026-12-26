import { describe, expect, it } from 'vitest';
import { canChangeZoneFlags, filterZones, positiveId, rankHasPermission } from './playerSupport';

describe('player support', () => {
	it('filters zones by either name, number and grant status', () => {
		const zones = [
			{id: 10, short_name: 'testone', long_name: 'The First Zone', flag_needed: '1', required: true, granted: true},
			{id: 20, short_name: 'testtwo', long_name: 'Another Zone', flag_needed: '', required: false, granted: false},
		];
		expect(filterZones(zones, 'FIRST', false)).toEqual([zones[0]]);
		expect(filterZones(zones, 'testtwo', false)).toEqual([zones[1]]);
		expect(filterZones(zones, '20', true)).toEqual([]);
		expect(filterZones(zones, '', true)).toEqual([zones[0]]);
	});
	it('requires a reason and a bounded selection', () => {
		expect(canChangeZoneFlags([1, 2], 'player request')).toBe(true);
		expect(canChangeZoneFlags([], 'reason')).toBe(false);
		expect(canChangeZoneFlags([1], ' ')).toBe(false);
		expect(canChangeZoneFlags(Array.from({length: 101}, (_, i) => i + 1), 'reason')).toBe(false);
		expect(canChangeZoneFlags([0], 'reason')).toBe(false);
	});
	it('validates guild links and decodes rank permission bits', () => {
		expect(positiveId('123')).toBe(123);
		expect(positiveId('01')).toBe(0);
		expect(positiveId('4294967296')).toBe(0);
		expect(rankHasPermission(128, 1)).toBe(true);
		expect(rankHasPermission(128, 2)).toBe(false);
		expect(rankHasPermission(1, 8)).toBe(true);
		expect(rankHasPermission(255, 0)).toBe(false);
	});
});
