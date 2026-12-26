import { describe, expect, it, vi } from 'vitest';
import { belongs, checkDoorNumber, copyPlacement, groundCorners, loadPlacements, movePlacement, nextPlacementId, overlayPlacements, placementPoint, placementPut, unplot } from './placementDraft';
import type { ContentRow, TableDesc, ZoneSummary } from './api-types';
import { plot } from './zoneMap';

const zone = { short: 'test', number: '12', version: '2' } as ZoneSummary;
const door = { id: '3', zone: 'test', version: '2', pos_x: '10', pos_y: '-20', pos_z: '5', doorid: '7', triggerdoor: '8' };
const stored: ContentRow = { table: 'doors', key: { id: '3' }, row: door, base_hash: 'hash', editable: true };
const descriptor: TableDesc = {
	name: 'doors', key: ['id'], editable: true, loaded: true, section: 'world', label: null, search: [], refs: [],
	live: 'reload', document: false,
	columns: Object.keys(door).map(name => ({ name, writable: true, hashed: true, data_type: 'varchar' })),
};

describe('placement editing', () => {
	it('moves server coordinates without swapping X and Y', () => {
		expect(movePlacement('doors', door, -30, 42)).toMatchObject({ pos_x: '-30', pos_y: '42', pos_z: '5' });
		expect(movePlacement('object', { xpos: '2', ypos: '4' }, 8, 9, 11)).toMatchObject({ xpos: '8', ypos: '9', zpos: '11' });
		expect(movePlacement('traps', {}, 1.2, 2.9, 4.8)).toEqual({ x: '1', y: '3', z: '5' });
	});
	it('translates the ground spawn box without changing its dimensions', () => {
		const box = { min_x: '0', max_x: '10', min_y: '10', max_y: '30', max_z: '5' };
		const moved = movePlacement('ground_spawns', box, -10, -20);
		expect(moved).toEqual({ min_x: '-15', max_x: '-5', min_y: '-30', max_y: '-10', max_z: '5' });
		expect(groundCorners(moved).map(p => [p.x, p.y])).toEqual([['-15', '-30'], ['-5', '-10']]);
		expect(placementPoint('ground_spawns', moved)).toMatchObject({ x: '-10', y: '-20', z: '5' });
	});
	it('inverts top-down map projection', () => {
		const point = placementPoint('doors', door);
		const frame = [point, { ...point, x: '-30', y: '50' }];
		const [marker] = plot([point], false, frame);
		const world = unplot(marker.x, marker.y, frame);
		expect(world.x).toBeCloseTo(10);
		expect(world.y).toBeCloseTo(-20);
	});
	it('matches shared versions only on supported tables', () => {
		expect(belongs('doors', { ...door, version: '-1' }, zone)).toBe(true);
		expect(belongs('doors', { ...door, version: '-1' }, zone, false)).toBe(false);
		expect(belongs('traps', { ...door, version: '-1' }, zone)).toBe(false);
		expect(belongs('object', { zoneid: '12', version: '2' }, zone)).toBe(true);
	});
	it('overlays edited and deleted draft rows and keeps original base hash', () => {
		const change = { table: 'doors', key: stored.key, op: 'update' as const, base_hash: 'old', before: door, after: { ...door, pos_x: '50' }, seq: 1 };
		const [row] = overlayPlacements('doors', zone, [stored], [change]);
		expect(row.row.pos_x).toBe('50');
		expect(placementPut(descriptor, { ...row.row, pos_y: '42' }, row)).toMatchObject({ op: 'update', base_hash: 'old', row: { pos_y: '42' } });
		expect(overlayPlacements('doors', zone, [stored], [{ ...change, op: 'delete', after: null }])).toEqual([]);
	});
	it('copies database identity and version while preserving linked door numbers', () => {
		expect(copyPlacement(descriptor, door, '99', '3')).toMatchObject({ key: { id: '99' }, row: { ...door, id: '99', version: '3' } });
		expect(() => copyPlacement({ ...descriptor, editable: false }, door, '99', '3')).toThrow();
	});
	it('reads generic filtered rows and excludes other versions', async () => {
		const api = {
			contentSearch: vi.fn()
				.mockResolvedValueOnce({ items: [{ ...stored, row: { ...door, version: '3' } }], next: '1' })
				.mockResolvedValueOnce({ items: [stored], next: null }),
		};
		expect(await loadPlacements(api, 'doors', zone)).toEqual([stored]);
		expect(api.contentSearch).toHaveBeenCalledTimes(2);
		expect(api.contentSearch).toHaveBeenLastCalledWith('doors', expect.objectContaining({ after: '1' }));
		expect(api.contentSearch).toHaveBeenCalledWith('doors', expect.objectContaining({ filters: { zone: 'test' }, full: true }));
	});
});

it('allocates the first unused positive ID, including other rows of the draft', async () => {
	const api = { contentSearch: vi.fn().mockResolvedValue({
		items: [{ key: { id: '1' } }, { key: { id: '4' } }], next: null,
	}) };
	expect(await nextPlacementId(api, 'doors', [{ id: '2' }])).toBe('3');
});

it('renders a draft-only insert and preserves its key when edited', () => {
	const change = { table: 'doors', key: stored.key, op: 'insert' as const, base_hash: null, before: null, after: door, seq: 1 };
	const [row] = overlayPlacements('doors', zone, [], [change]);
	expect(row.draft?.op).toBe('insert');
	expect(placementPut(descriptor, { ...row.row, pos_x: '20' }, row)).toMatchObject({ op: 'insert', key: stored.key, row: { ...door, pos_x: '20' } });
});

it('rejects reversed ground spawn bounds before staging', () => {
	expect(() => placementPut({ ...descriptor, name: 'ground_spawns' }, { min_x: '10', max_x: '0' })).toThrow(/minimum/);
});

it('rejects duplicate door numbers including shared doors', () => {
	const shared = { ...stored, row: { ...door, version: '-1' } };
	expect(() => checkDoorNumber(door, [shared])).toThrow(/already used/);
	expect(() => checkDoorNumber({ ...door, doorid: '256' }, [])).toThrow(/0 to 255/);
	expect(() => checkDoorNumber(door, [stored], stored)).not.toThrow();
});
