import type { Api } from './api';
import type { ChangeSetRow, ContentRow, RowValues, TableDesc, ZoneSummary } from './api-types';
import { paceBatch } from './drafts';
import { buildPut, defaultsOf, keyOf, valuesOf } from './rowform';
import { plot, type MapPoint } from './zoneMap';

export const placements = {
	doors: { label: 'Doors', zone: 'zone', xyz: ['pos_x', 'pos_y', 'pos_z'], shared: true },
	zone_points: { label: 'Zone lines', zone: 'zone', xyz: ['x', 'y', 'z'], shared: true },
	traps: { label: 'Traps', zone: 'zone', xyz: ['x', 'y', 'z'], shared: false },
	ground_spawns: { label: 'Ground spawns', zone: 'zoneid', xyz: ['min_x', 'min_y', 'max_z'], shared: true },
	object: { label: 'World objects', zone: 'zoneid', xyz: ['xpos', 'ypos', 'zpos'], shared: true },
} as const;
export type PlacementTable = keyof typeof placements;
export const placementTables = Object.keys(placements) as PlacementTable[];
export { placementPublishNote } from './layouts/placement';
export const MAX_PLACEMENTS = 5000;

export function placementZone(table: PlacementTable, zone: ZoneSummary): string {
	return placements[table].zone === 'zone' ? zone.short : zone.number;
}

export function belongs(table: PlacementTable, row: RowValues, zone: ZoneSummary, shared = true): boolean {
	return row[placements[table].zone]?.toLowerCase() === placementZone(table, zone).toLowerCase() &&
		(row.version === zone.version || (shared && placements[table].shared && row.version === '-1'));
}

export function newPlacement(t: TableDesc, table: PlacementTable, zone: ZoneSummary): RowValues {
	const values = defaultsOf(t);
	values[placements[table].zone] = placementZone(table, zone);
	values.version = zone.version;
	for (const col of placements[table].xyz) if (col in values) values[col] = '';
	return values;
}

export function placementPoint(table: PlacementTable, row: RowValues): MapPoint {
	const [x, y, z] = placements[table].xyz;
	const center = (lo: string, hi: string) => row[lo] != null && row[hi] != null && row[lo] !== '' && row[hi] !== ''
		? String((Number(row[lo]) + Number(row[hi])) / 2) : '';
	return {
		kind: table === 'doors' ? 'door' : table === 'traps' ? 'trap' : table === 'zone_points' ? 'exit' : 'safe',
		id: row.id ?? '', version: row.version ?? '',
		x: table === 'ground_spawns' ? center('min_x', 'max_x') : row[x] ?? '',
		y: table === 'ground_spawns' ? center('min_y', 'max_y') : row[y] ?? '',
		z: row[z] ?? '', heading: row.heading ?? '',
		label: row.name ?? row.objectname ?? row.target_zone_id ?? '',
	};
}

export function movePlacement(table: PlacementTable, row: RowValues, x: number, y: number, z?: number): RowValues {
	const [cx, cy, cz] = placements[table].xyz;
	const result = { ...row };
	if (table === 'ground_spawns') {
		const halfX = row.min_x === '' || row.max_x === '' ? 0 : (Number(row.max_x) - Number(row.min_x)) / 2;
		const halfY = row.min_y === '' || row.max_y === '' ? 0 : (Number(row.max_y) - Number(row.min_y)) / 2;
		result.min_x = String(x - halfX); result.max_x = String(x + halfX);
		result.min_y = String(y - halfY); result.max_y = String(y + halfY);
	} else {
		result[cx] = String(table === 'traps' ? Math.round(x) : x);
		result[cy] = String(table === 'traps' ? Math.round(y) : y);
	}
	if (z !== undefined) result[cz] = String(table === 'traps' ? Math.round(z) : z);
	return result;
}

export function groundCorners(row: RowValues): MapPoint[] {
	const point = placementPoint('ground_spawns', row);
	return [{ ...point, x: row.min_x ?? '', y: row.min_y ?? '' }, { ...point, x: row.max_x ?? '', y: row.max_y ?? '' }];
}

// Invert the top-down ZoneMap projection using two known world points.
export function unplot(x: number, y: number, frame: MapPoint[]) {
	const a: MapPoint = { kind: 'safe', id: '', version: '', label: '', x: '0', y: '0', z: '0', heading: '' };
	const b = { ...a, x: '1', y: '1' };
	const [origin, unit] = plot([a, b], false, frame);
	const scale = origin.x - unit.x;
	return { x: (origin.x - x) / scale, y: (origin.y - y) / scale };
}

export interface PlacementRow {
	key: RowValues;
	row: RowValues;
	base_hash: string | null;
	editable?: boolean;
	draft?: ChangeSetRow;
}
export const placementKey = (key: RowValues) => JSON.stringify(Object.entries(key).sort());

export function overlayPlacements(table: PlacementTable, zone: ZoneSummary, published: ContentRow[], draft: ChangeSetRow[]): PlacementRow[] {
	const rows = new Map<string, PlacementRow>(published.map(r => [placementKey(r.key), r]));
	for (const change of draft.filter(r => r.table === table)) {
		const key = placementKey(change.key);
		if (change.op === 'delete' || !change.after || !belongs(table, change.after, zone)) {
			rows.delete(key);
		} else {
			rows.set(key, { key: change.key, row: change.after, base_hash: change.base_hash, editable: rows.get(key)?.editable, draft: change });
		}
	}
	return [...rows.values()];
}

export async function loadPlacements(api: Pick<Api, 'contentSearch'>, table: PlacementTable, zone: ZoneSummary): Promise<ContentRow[]> {
	const rows: ContentRow[] = [];
	let after = '';
	let read = 0;
	do {
		await paceBatch(read++);
		const page = await api.contentSearch(table, { filters: { [placements[table].zone]: placementZone(table, zone) }, after, limit: 200, full: true });
		for (const item of page.items) {
			const { key, row, base_hash, editable } = item;
			if (!row || typeof base_hash !== 'string' || typeof editable !== 'boolean') throw new Error('Placement row could not be read.');
			if (belongs(table, row, zone)) rows.push({ table, key, row, base_hash, editable });
		}
		if (rows.length > MAX_PLACEMENTS || (page.next && Number(page.next) >= MAX_PLACEMENTS)) throw new Error('Too many placement rows. Narrow the zone selection.');
		if (page.next === after) throw new Error('Placement list did not advance.');
		after = page.next ?? '';
	} while (after);
	return rows;
}

export function checkDoorNumber(values: RowValues, rows: PlacementRow[], existing?: PlacementRow) {
	const number = values.doorid ?? '';
	if (!/^\d+$/.test(number) || Number(number) > 255) throw new Error('Door number must be from 0 to 255.');
	if (rows.some(row => (!existing || placementKey(row.key) !== placementKey(existing.key)) &&
		Number(row.row.doorid) === Number(number) && (values.version === '-1' || row.row.version === '-1' || row.row.version === values.version))) {
		throw new Error('Door number is already used in this zone version.');
	}
}

export function placementPut(t: TableDesc, values: RowValues, existing?: PlacementRow) {
	if (t.name === 'ground_spawns' && (Number(values.min_x) > Number(values.max_x) || Number(values.min_y) > Number(values.max_y))) {
		throw new Error('Ground spawn minimum coordinates must not exceed maximum coordinates.');
	}
	const built = buildPut(t, existing?.draft?.op === 'insert' || !existing ? 'insert' : 'update', valuesOf(t, values),
		{ original: existing?.row, baseHash: existing?.base_hash });
	if (!built.ok) throw new Error(built.error + (built.problems ? ': ' + Object.entries(built.problems).map(([k, v]) => k + ' ' + v).join(', ') : ''));
	return built.put;
}

export function copyPlacement(t: TableDesc, row: RowValues, id: string, version: string) {
	if (!t.editable || t.key.length !== 1 || t.key[0] !== 'id') throw new Error('Placement table cannot be copied.');
	const values = { ...valuesOf(t, row), id, version };
	return { table: t.name, key: keyOf(t, values), row: values, op: 'insert' as const, partial: true };
}

/** The generic list is ordered by primary key. Find the first positive unused ID, including this draft's inserts. */
export async function nextPlacementId(api: Pick<Api, 'contentSearch'>, table: PlacementTable, reserved: RowValues[] = []): Promise<string> {
	const used = new Set(reserved.map(key => Number(key.id)));
	let candidate = 1;
	let after = '';
	let pages = 0;
	do {
		await paceBatch(pages++);
		const page = await api.contentSearch(table, { after, limit: 500 });
		for (const item of page.items) {
			const id = Number(item.key.id);
			if (!Number.isSafeInteger(id)) throw new Error('Placement table has an invalid ID.');
			while (used.has(candidate)) candidate++;
			if (candidate > 2147483647) throw new Error('No free placement ID.');
			if (id > candidate) return String(candidate);
			if (id === candidate) candidate++;
		}
		if (page.next === after) throw new Error('Placement ID list did not advance.');
		after = page.next ?? '';
	} while (after);
	while (used.has(candidate)) candidate++;
	if (candidate > 2147483647) throw new Error('No free placement ID.');
	return String(candidate);
}
