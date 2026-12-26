import { expect, it, vi } from 'vitest';
import { loadZoneCopySource, stageZoneCopy, zoneCopyPlan, zoneRowLink } from './zoneCopy';
import type { Api } from './api';
import type { RowValues, ZoneDetail } from './api-types';

const sourceZone: RowValues = {
	id: '100',
	short_name: 'freportw',
	long_name: 'West Freeport',
	zoneidnumber: '9',
	version: '0',
	safe_x: '10',
	safe_y: '20',
	safe_z: '5',
	note: null,
};

const spawnV0a: RowValues = { id: '502', zone: 'freportw', version: '0', spawngroupID: '44', x: '1', y: '2', z: '3', pathgrid: '0', content_flags: null };
const spawnV0b: RowValues = { id: '501', zone: 'freportw', version: '0', spawngroupID: '45', x: '4', y: '5', z: '6', pathgrid: '7', content_flags: 'flag_a' };
const spawnShared: RowValues = { id: '500', zone: 'freportw', version: '-1', spawngroupID: '46', x: '7', y: '8', z: '9', pathgrid: '0', content_flags: null };

const detail: ZoneDetail = {
	zone: {
		id: '100', number: '9', version: '0', short: 'freportw', long: 'West Freeport',
		expansion: '0', bind: '1', combat: '1', min: '0', max: '0',
		x: '10', y: '20', z: '5', type: '4', outdoor: '1', hotzone: '0', levitate: '1',
	},
	points: [
		{ kind: 'spawn', id: '502', version: '0', x: '1', y: '2', z: '3', heading: '0', label: '44' },
		{ kind: 'spawn', id: '500', version: '-1', x: '7', y: '8', z: '9', heading: '0', label: '46' },
		{ kind: 'door', id: '900', version: '0', x: '0', y: '0', z: '0', heading: '0', label: 'DOOR' },
		{ kind: 'spawn', id: '501', version: '0', x: '4', y: '5', z: '6', heading: '0', label: '45' },
	],
	more: false,
};

it('copies every zone column except id and version while preserving NULLs', () => {
	const plan = zoneCopyPlan(sourceZone, { newId: '200', newVersion: '1' });
	expect(plan.rows).toEqual([
		{
			table: 'zone',
			op: 'insert',
			key: { id: '200' },
			row: { ...sourceZone, id: '200', version: '1' },
		},
	]);
	expect(plan.rows[0].row?.note).toBeNull();
	expect(sourceZone.id).toBe('100');
});

it('copies only source-version spawn2 rows with consecutive new IDs and skips version -1', () => {
	const plan = zoneCopyPlan(sourceZone, {
		newId: '200',
		newVersion: '2',
		copySpawns: true,
		firstSpawnId: '9000',
		spawns: [spawnV0a, spawnShared, spawnV0b],
		truncated: false,
	});
	expect(plan.rows.map(r => [r.table, r.key.id, r.row?.version])).toEqual([
		['zone', '200', '2'],
		['spawn2', '9000', '2'],
		['spawn2', '9001', '2'],
	]);
	expect(plan.rows[1].row).toEqual({ ...spawnV0b, id: '9000', version: '2' });
	expect(plan.rows[2].row).toEqual({ ...spawnV0a, id: '9001', version: '2' });
	expect(plan.rows[2].row?.content_flags).toBeNull();
});

it('refuses invalid IDs, out-of-range versions, truncated lists, missing spawns and mismatched zones', () => {
	expect(() => zoneCopyPlan(sourceZone, { newId: '100', newVersion: '1' })).toThrow();
	expect(() => zoneCopyPlan(sourceZone, { newId: '0', newVersion: '1' })).toThrow();
	expect(() => zoneCopyPlan(sourceZone, { newId: '200', newVersion: '0' })).toThrow();
	expect(() => zoneCopyPlan(sourceZone, { newId: '200', newVersion: '32768' })).toThrow();
	expect(() => zoneCopyPlan({ ...sourceZone, version: '2' }, { newId: '200', newVersion: '2' })).toThrow();
	expect(() => zoneCopyPlan(sourceZone, {
		newId: '200', newVersion: '1', copySpawns: true, firstSpawnId: '9000', spawns: [spawnV0a], truncated: true,
	})).toThrow(/truncated/);
	expect(() => zoneCopyPlan(sourceZone, {
		newId: '200', newVersion: '1', copySpawns: true, firstSpawnId: '9000',
	})).toThrow();
	expect(() => zoneCopyPlan(sourceZone, {
		newId: '200', newVersion: '1', copySpawns: true, firstSpawnId: '0', spawns: [spawnV0a],
	})).toThrow();
	expect(() => zoneCopyPlan(sourceZone, {
		newId: '200', newVersion: '1', copySpawns: true, firstSpawnId: '9000',
		spawns: [{ ...spawnV0a, zone: 'otherzone' }],
	})).toThrow(/does not belong/);
});

it('loads full zone and source-version spawn2 rows via paged content search and refuses truncated point lists', async () => {
	const api = {
		contentRow: vi.fn().mockResolvedValue({ row: sourceZone, base_hash: 'z', editable: true }),
		contentSearch: vi.fn()
			.mockResolvedValueOnce({ items: [{ key: { id: '501' }, row: spawnV0b, base_hash: 's1', editable: true }], next: '1' })
			.mockResolvedValueOnce({ items: [{ key: { id: '502' }, row: spawnV0a, base_hash: 's2', editable: true }], next: null }),
	};
	const loaded = await loadZoneCopySource(api as unknown as Api, detail, true);
	expect(loaded.sourceZone).toEqual(sourceZone);
	expect(loaded.spawns).toEqual([spawnV0b, spawnV0a]);
	expect(api.contentSearch).toHaveBeenCalledTimes(2);
	expect(api.contentSearch).toHaveBeenLastCalledWith('spawn2', {
		full: true, zone: 'freportw', filters: { version: '0' }, after: '1', limit: 200,
	});
	expect(api.contentRow).toHaveBeenCalledTimes(1);

	await expect(loadZoneCopySource(api as unknown as Api, { ...detail, more: true }, true)).rejects.toThrow(/truncated/);
	expect(api.contentRow).toHaveBeenCalledTimes(1);
});

it('refuses missing or read-only source spawn points', async () => {
	const api = {
		contentRow: vi.fn().mockResolvedValue({ row: sourceZone, editable: true }),
		contentSearch: vi.fn()
			.mockResolvedValueOnce({ items: [], next: null })
			.mockResolvedValueOnce({ items: [{ key: { id: '501' }, row: spawnV0b, editable: false }], next: null }),
	};
	await expect(loadZoneCopySource(api, detail, true)).rejects.toThrow(/changed/);
	await expect(loadZoneCopySource(api, detail, true)).rejects.toThrow(/read-only/);
});

it('stages zone copy rows in a new draft and stops on row problems', async () => {
	const plan = zoneCopyPlan(sourceZone, {
		newId: '200', newVersion: '1', copySpawns: true, firstSpawnId: '9000', spawns: [spawnV0b],
	});
	const api = {
		createChangeset: vi.fn().mockResolvedValue({ id: 91 }),
		putRow: vi.fn()
			.mockResolvedValueOnce({ problems: [] })
			.mockResolvedValueOnce({ problems: [{ message: 'duplicate id', error: true }] }),
	};
	const progress = vi.fn();
	await expect(stageZoneCopy(api as unknown as Api, plan, progress)).rejects.toThrow(/problems/);
	expect(api.putRow).toHaveBeenCalledTimes(2);
	expect(progress).toHaveBeenLastCalledWith(91, 2);
});

it('builds the generic content row editor link for a zone row', () => {
	expect(zoneRowLink('100')).toBe('#/content/zone/row?key=' + encodeURIComponent('{"id":"100"}'));
});

it('copies exact-version placement rows with new IDs and keeps door numbers', () => {
	const row = { id: '900', zone: 'freportw', version: '0', doorid: '4', triggerdoor: '5' };
	const descriptor = {
		name: 'doors', key: ['id'], editable: true,
		columns: Object.keys(row).map(name => ({ name, hashed: true, writable: true })),
	} as import('./api-types').TableDesc;
	const plan = zoneCopyPlan(sourceZone, {
		newId: '200', newVersion: '2', placements: [{
			table: 'doors', descriptor, firstId: '901', rows: [row, { ...row, version: '-1' }],
		}],
	});
	expect(plan.rows).toHaveLength(2);
	expect(plan.rows[1]).toMatchObject({ table: 'doors', key: { id: '901' }, row: { ...row, id: '901', version: '2' } });
});
