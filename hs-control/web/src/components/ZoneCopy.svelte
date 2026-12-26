<script lang="ts">
	import { untrack } from 'svelte';
	import { api } from '../lib/state.svelte';
	import type { ZoneDetail, TableDesc, RowValues } from '../lib/api-types';
	import { placementTables, placements, loadPlacements, type PlacementTable } from '../lib/placementDraft';
	import { errorText } from '../lib/format';
	import { loadZoneCopySource, stageZoneCopy, zoneCopyPlan, zoneRowLink, type ZoneCopyPlan } from '../lib/zoneCopy';

	let { detail, tables }: { detail: ZoneDetail; tables: TableDesc[] } = $props();
	let opened = $state(false);
	let placementRows = $state<Partial<Record<PlacementTable, RowValues[]>>>({});
	let enabled = $state<Partial<Record<PlacementTable, boolean>>>({});
	let firstIds = $state<Partial<Record<PlacementTable, string>>>({});
	let reading = $state(false);
	let readError = $state('');
	const available = $derived(placementTables.filter(name => tables.some(t => t.name === name && t.editable)));

	async function readPlacements(names: PlacementTable[]) {
		if (reading || draft) return;
		reading = true;
		invalidate();
		readError = '';
		for (const name of names) {
			enabled[name] = true;
			try {
				const rows = await loadPlacements(api, name, detail.zone);
				placementRows[name] = rows.filter(r => r.row.version === detail.zone.version).map(r => r.row);
			} catch (e) {
				placementRows[name] = undefined;
				readError = errorText(e);
			}
		}
		reading = false;
	}
	$effect(() => { if (opened) { const names = available; untrack(() => void readPlacements(names)); } });

	let newId = $state('');
	let newVersion = $state('');
	let copySpawns = $state(false);
	let firstSpawnId = $state('');
	let plan = $state.raw<ZoneCopyPlan>();
	let loading = $state(false);
	let busy = $state(false);
	let error = $state('');
	let draft = $state(0);
	let staged = $state(0);

	const sourceSpawnCount = $derived(
		detail.points.filter(p => p.kind === 'spawn' && p.version === detail.zone.version).length,
	);

	function invalidate() {
		plan = undefined;
		error = '';
	}

	async function preview() {
		if (loading || busy || draft || reading) return;
		loading = true;
		plan = undefined;
		error = '';
		try {
			const { sourceZone, spawns } = await loadZoneCopySource(api, detail, copySpawns);
			const copies = [];
			for (const name of available.filter(name => enabled[name])) {
				const rows = await loadPlacements(api, name, detail.zone);
				const matching = rows.filter(r => r.row.version === detail.zone.version).map(r => r.row);
				placementRows[name] = matching;
				copies.push({ table: name, descriptor: tables.find(t => t.name === name)!, firstId: firstIds[name]?.trim() ?? '', rows: matching });
			}
			plan = zoneCopyPlan(sourceZone, {
				newId: newId.trim(),
				newVersion: newVersion.trim(),
				copySpawns,
				firstSpawnId: firstSpawnId.trim(),
				spawns,
				truncated: detail.more,
				placements: copies,
			});
		} catch (e) {
			error = errorText(e);
		} finally {
			loading = false;
		}
	}

	async function stage() {
		if (busy || !plan || draft) return;
		busy = true;
		error = '';
		try {
			await stageZoneCopy(api, plan, (id, count) => { draft = id; staged = count; });
		} catch (e) {
			error = errorText(e);
		} finally {
			busy = false;
		}
	}
</script>

<details bind:open={opened}>
	<summary>Copy zone to a new version</summary>
	<p class="muted">
		Copies stored zone row #{detail.zone.id} ({detail.zone.short}, version {detail.zone.version}) into a new draft.
		Only exact-version placements are copied. NPC paths and shared placements already apply across versions.
		<a href={zoneRowLink(detail.zone.id)}>Edit source zone row</a>
	</p>
	<form onsubmit={e => { e.preventDefault(); void preview(); }} oninput={invalidate}>
		<fieldset disabled={loading || busy || reading || !!draft}>
			<div class="row">
				<label>Unused new zone row ID <input inputmode="numeric" bind:value={newId} /></label>
				<label>New version (1–32767) <input inputmode="numeric" bind:value={newVersion} /></label>
			</div>
			<div class="row">
				<label>
					<input type="checkbox" bind:checked={copySpawns} onchange={invalidate} />
					Also copy spawn points ({sourceSpawnCount} in version {detail.zone.version}; version −1 points already apply to every version)
				</label>
			</div>
			{#if copySpawns}
				{#if detail.more}
					<p class="notice">This zone’s map point list is truncated at 5,000 records. Copying spawn points is refused until all points can be read.</p>
				{:else if sourceSpawnCount > 0}
					<div class="row">
						<label>First unused spawn2 ID <input inputmode="numeric" bind:value={firstSpawnId} /></label>
					</div>
				{:else}
					<p class="muted">No version-{detail.zone.version} spawn points to copy.</p>
				{/if}
			{/if}
			{#each placementTables as name}
				<label><input type="checkbox" checked={available.includes(name) && !!enabled[name]} disabled={reading || !available.includes(name)} onchange={e => { enabled[name] = e.currentTarget.checked; invalidate(); }} />
					Copy {placements[name].label} ({available.includes(name) ? placementRows[name]?.length ?? 'unavailable' : 'read-only or unavailable'})
				</label>
				{#if available.includes(name) && enabled[name] && placementRows[name]?.length}
					<label>First unused {placements[name].label} ID <input inputmode="numeric" value={firstIds[name] ?? ''} oninput={e => firstIds[name] = e.currentTarget.value} /></label>
				{/if}
			{/each}
			{#if readError}<p role="alert">{readError} Uncheck any unavailable table to omit it, or retry the preview.</p>{/if}
			{#if reading}<p>Reading placement counts…</p>{/if}
			<p>{1 + (copySpawns ? sourceSpawnCount : 0) + available.reduce((sum, name) => sum + (enabled[name] ? placementRows[name]?.length ?? 0 : 0), 0)} rows will be staged.</p>
			<button disabled={loading || reading || (copySpawns && detail.more)}>{loading ? 'Reading rows…' : 'Preview draft rows'}</button>
		</fieldset>
	</form>

	{#if plan}
		<p>{plan.title} · {plan.rows.length} rows</p>
		<div class="preview">
			{#each plan.rows as row}
				<p>{row.op} {row.table} {JSON.stringify(row.key)}{#if row.row?.version !== undefined} · version {row.row.version}{/if}</p>
			{/each}
		</div>
		{#if !draft}<button disabled={busy} onclick={stage}>Stage in new draft</button>{/if}
		{#if draft}
			<p role="status">Confirmed {staged} of {plan.rows.length} rows in <a href={'#/changesets/' + draft}>draft #{draft}</a>.</p>
		{/if}
	{/if}
	{#if error}<p class="error" role="alert">{error} {draft ? 'Inspect the incomplete draft before retrying.' : ''}</p>{/if}
</details>

<style>
	fieldset { border: 0; padding: 0; }
	.preview { max-height: 12rem; overflow: auto; }
</style>
