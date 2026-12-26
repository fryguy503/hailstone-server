import type { Api } from './api';
import type { PutRow, RowValues, ZoneDetail, TableDesc } from './api-types';
import { paceBatch } from './drafts';
import { href } from './router';
import { keyParam } from './rowform';
import { copyPlacement, placements, type PlacementTable, MAX_PLACEMENTS } from './placementDraft';
import { spawnId } from './spawnEditor';

export type ZoneCopyPlan = { title: string; rows: PutRow[] };

export interface ZoneCopyOptions {
	newId: string;
	newVersion: string;
	copySpawns?: boolean;
	firstSpawnId?: string;
	spawns?: RowValues[];
	truncated?: boolean;
	placements?: { table: PlacementTable; descriptor: TableDesc; firstId: string; rows: RowValues[] }[];
}

const MAX_VERSION = 32767;
const MAX_INT32 = 2147483647;

function validNewVersion(value?: string | null): value is string {
	return !!value && /^[1-9]\d*$/.test(value) && Number(value) <= MAX_VERSION;
}

function validSourceVersion(value?: string | null): value is string {
	return !!value && /^(?:0|[1-9]\d*)$/.test(value) && Number(value) <= MAX_VERSION;
}

export function zoneRowLink(id: string): string {
	return href('/content/zone/row', { key: keyParam({ id }) });
}

export function zoneCopyPlan(sourceZone: RowValues, opts: ZoneCopyOptions): ZoneCopyPlan {
	if (!spawnId(sourceZone.id)) throw new Error('Source zone row has an invalid ID.');
	const shortName = sourceZone.short_name ?? '';
	if (!shortName) throw new Error('Source zone row is missing short_name.');
	const sourceVersion = sourceZone.version;
	if (!validSourceVersion(sourceVersion)) throw new Error('Source zone row has an invalid version.');

	if (!spawnId(opts.newId)) throw new Error('Enter an unused positive zone row ID (1–2147483647).');
	if (opts.newId === sourceZone.id) throw new Error('Choose a different zone row ID than the source.');
	if (!validNewVersion(opts.newVersion)) throw new Error('New version must be an integer from 1 to 32767.');
	if (opts.newVersion === sourceVersion) throw new Error('Choose a different version than the source zone.');

	const zoneCopy: RowValues = { ...sourceZone, id: opts.newId, version: opts.newVersion };
	const rows: PutRow[] = [
		{ table: 'zone', op: 'insert', key: { id: opts.newId }, row: zoneCopy },
	];

	if (opts.copySpawns) {
		if (opts.truncated) {
			throw new Error('The zone point list is truncated; cannot copy all spawn points safely.');
		}
		if (!opts.spawns) {
			throw new Error('Spawn points could not be read; cannot copy spawn points.');
		}
		const matching: RowValues[] = [];
		for (const row of opts.spawns) {
			if ((row.zone ?? '').toLowerCase() !== shortName.toLowerCase()) {
				throw new Error(`Spawn point #${row.id ?? '?'} does not belong to zone ${shortName}.`);
			}
			// Version -1 spawn points already apply to every version; only copy source-version points.
			if (row.version === sourceVersion) {
				if (!spawnId(row.id)) throw new Error('A source spawn point has an invalid ID.');
				matching.push(row);
			}
		}
		matching.sort((a, b) => Number(a.id) - Number(b.id));
		if (matching.length) {
			if (!spawnId(opts.firstSpawnId)) {
				throw new Error('Enter a first unused spawn2 ID (1–2147483647).');
			}
			const start = Number(opts.firstSpawnId);
			if (start + matching.length - 1 > MAX_INT32) {
				throw new Error('Consecutive spawn2 IDs exceed the maximum 32-bit ID.');
			}
			for (let i = 0; i < matching.length; i++) {
				const id = String(start + i);
				rows.push({
					table: 'spawn2',
					op: 'insert',
					key: { id },
					row: { ...matching[i], id, version: opts.newVersion },
				});
			}
		}
	}

	for (const copy of opts.placements ?? []) {
		const { table, descriptor, firstId } = copy;
		if (table !== descriptor.name || !descriptor.editable) throw new Error('Placement table cannot be copied.');
		const matching = copy.rows.filter(row => row.version === sourceVersion);
		if (!matching.length) continue;
		if (!spawnId(firstId) || Number(firstId) + matching.length - 1 > MAX_INT32) {
			throw new Error('Enter a valid first unused ID for ' + placements[table].label + '.');
		}
		const zoneColumn = placements[table].zone;
		const zoneValue = zoneColumn === 'zone' ? shortName : sourceZone.zoneidnumber;
		for (const [i, row] of matching.entries()) {
			if (row[zoneColumn]?.toLowerCase() !== zoneValue?.toLowerCase()) throw new Error('Placement belongs to another zone.');
			rows.push(copyPlacement(descriptor, row, String(Number(firstId) + i), opts.newVersion));
		}
	}
	if (rows.length > MAX_PLACEMENTS) throw new Error('Copy exceeds ' + MAX_PLACEMENTS + ' draft rows.');

	return {
		title: `Copy zone ${shortName} v${sourceVersion} to v${opts.newVersion} (#${opts.newId})`,
		rows,
	};
}

export async function loadZoneCopySource(
	api: Pick<Api, 'contentRow' | 'contentSearch'>,
	detail: ZoneDetail,
	copySpawns: boolean,
): Promise<{ sourceZone: RowValues; spawns: RowValues[] }> {
	if (copySpawns && detail.more) {
		throw new Error('The zone point list is truncated; cannot copy all spawn points safely.');
	}
	const zoneRes = await api.contentRow('zone', { id: detail.zone.id });
	if (!zoneRes.editable) throw new Error('Zone table is read-only.');
	if (
		zoneRes.row.id !== detail.zone.id ||
		(zoneRes.row.short_name ?? '').toLowerCase() !== detail.zone.short.toLowerCase() ||
		zoneRes.row.version !== detail.zone.version
	) {
		throw new Error('This zone changed. Refresh before copying.');
	}
	const spawns: RowValues[] = [];
	if (copySpawns) {
		const ids = detail.points
			.filter(p => p.kind === 'spawn' && p.version === detail.zone.version)
			.sort((a, b) => Number(a.id) - Number(b.id))
			.map(p => p.id);
		const expected = new Set(ids);
		const found = new Map<string, RowValues>();
		let after = '';
		let pages = 0;
		do {
			await paceBatch(pages++);
			const page = await api.contentSearch('spawn2', {
				full: true, zone: detail.zone.short, filters: { version: detail.zone.version }, after, limit: 200,
			});
			for (const res of page.items) {
				if (!res.editable) throw new Error('Spawn point table is read-only.');
				const id = res.key.id ?? '';
				if (!res.row || !expected.has(id) || found.has(id) || res.row.id !== id ||
					(res.row.zone ?? '').toLowerCase() !== detail.zone.short.toLowerCase() ||
					res.row.version !== detail.zone.version) {
					throw new Error(`Spawn point #${id} changed. Refresh before copying.`);
				}
				found.set(id, res.row);
			}
			if (page.next === after) throw new Error('Spawn point list did not advance.');
			after = page.next ?? '';
		} while (after);
		for (const id of ids) {
			const row = found.get(id);
			if (!row) throw new Error(`Spawn point #${id} changed. Refresh before copying.`);
			spawns.push(row);
		}
	}
	return { sourceZone: zoneRes.row, spawns };
}

export async function stageZoneCopy(
	api: Pick<Api, 'createChangeset' | 'putRow'>,
	plan: ZoneCopyPlan,
	progress: (id: number, count: number) => void,
) {
	const { id } = await api.createChangeset(plan.title, 'Zone copy');
	let staged = 0;
	progress(id, staged);
	for (const put of plan.rows) {
		await paceBatch(staged);
		const answer = await api.putRow(id, put);
		progress(id, ++staged);
		if (answer.problems?.length) throw new Error('Resolve row problems in the draft before continuing.');
	}
}
