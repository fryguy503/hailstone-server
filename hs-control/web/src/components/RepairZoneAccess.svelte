<script lang="ts">
	import { onMount } from 'svelte';
	import { api, can } from '../lib/state.svelte';
	import { errorText } from '../lib/format';
	import { canChangeZoneFlags, filterZones, type ZoneAccess } from '../lib/playerSupport';

	let { character }: { character: number } = $props();
	let zones = $state<ZoneAccess[]>([]);
	let selected = $state<number[]>([]);
	let query = $state('');
	let grantedOnly = $state(false);
	let reason = $state('');
	let busy = $state(false);
	let error = $state('');
	let message = $state('');
	let warnings = $state<string[]>([]);
	const manage = $derived(can('players.manage'));
	const shown = $derived(filterZones(zones, query, grantedOnly));
	const ready = $derived(manage && !busy && canChangeZoneFlags(selected, reason));

	async function load() {
		busy = true;
		error = '';
		try {
			zones = (await api.call<{zones: ZoneAccess[]}>('GET repair/zone-flags', {query: {character}})).zones;
			selected = [];
		} catch (e) {
			error = errorText(e);
			zones = [];
		} finally { busy = false; }
	}
	onMount(() => { void load(); });

	async function change(grant: boolean) {
		if (!ready || !confirm(`${grant ? 'Grant' : 'Revoke'} ${selected.length} zone access flags for character #${character}? The player must be offline and the change applies at next login.`)) return;
		busy = true;
		error = message = '';
		warnings = [];
		try {
			const result = await api.call<{message: string; warnings: string[]}>('POST repair/zone-flags',
				{body: {character, zones: selected, grant, reason: reason.trim()}});
			message = result.message;
			warnings = result.warnings;
			reason = '';
			await load();
		} catch (e) { error = errorText(e); }
		finally { busy = false; }
	}
</script>

<section class="panel">
	<div class="row">
		<h3>Zone access</h3>
		<button disabled={busy} onclick={load}>Refresh</button>
	</div>
	<p>The player must be offline to change flags. Changes apply at next login.</p>
	{#if error}<p class="error" role="alert">{error}</p>{/if}
	{#if message}<p role="status">{message}</p>{/if}
	{#each warnings as warning}<p class="warn">{warning}</p>{/each}
	<div class="row">
		<label>Search zones <input type="search" bind:value={query} /></label>
		<label><input type="checkbox" bind:checked={grantedOnly} /> Granted only</label>
	</div>
	<div class="zone-list">
		<table>
			<thead><tr>{#if manage}<th>Select</th>{/if}<th>Zone</th><th>Flag needed</th><th>Granted</th></tr></thead>
			<tbody>
				{#each shown as zone (zone.id)}
					<tr>
						{#if manage}<td><input type="checkbox" aria-label={`Select zone ${zone.long_name || zone.id}`} checked={selected.includes(zone.id)} onchange={e => { selected = e.currentTarget.checked ? [...selected, zone.id] : selected.filter(id => id !== zone.id); }} disabled={busy || (!selected.includes(zone.id) && selected.length >= 100)} /></td>{/if}
						<td>{zone.long_name || 'Unknown zone'} ({zone.short_name || '—'}, #{zone.id})</td>
						<td>{zone.required ? zone.flag_needed : 'No'}</td><td>{zone.granted ? 'Yes' : 'No'}</td>
					</tr>
				{:else}
					<tr><td colspan={manage ? 4 : 3}>No matching zones.</td></tr>
				{/each}
			</tbody>
		</table>
	</div>
	{#if manage}
		<div class="row">
			<span>{selected.length} selected (max 100)</span>
			<label>Reason <input bind:value={reason} disabled={busy} /></label>
			<button disabled={!ready} onclick={() => change(true)}>Grant</button>
			<button disabled={!ready} onclick={() => change(false)}>Revoke</button>
		</div>
	{/if}
</section>
<style>
	.zone-list { max-height: 26rem; overflow: auto; }
</style>
