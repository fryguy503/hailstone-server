<script lang="ts">
	import { api } from '../lib/state.svelte';
	import { ApiError } from '../lib/api';
	import { eligibleHosts, exclusiveOperation, moveConfirm, moveOutcome, operationError } from '../lib/clusterOps';
	import type { ClusterHost, ClusterZone, ZoneMoveResult } from '../lib/api-types';
	import { zoneText } from '../lib/cluster';
	let { hosts, source, zone, disabled, refresh, close }: { hosts: ClusterHost[]; source: ClusterHost; zone: ClusterZone; disabled: boolean; refresh: () => Promise<void>; close: () => void } = $props();
	let target = $state('');
	let busy = $state(false);
	let note = $state('');
	let result = $state<ZoneMoveResult | null>(null);
	const currentSource = $derived(hosts.find(h => h.host === source.host));
	const currentZone = $derived(currentSource?.zones.find(z => z.zone_id === zone.zone_id && z.instance_id === zone.instance_id));
	const eligible = $derived(currentSource && currentZone ? eligibleHosts(hosts, currentSource, currentZone) : []);
	async function move() {
		if (busy || disabled || !eligible.some(h => h.host === target) || !confirm(moveConfirm(zoneText(zone), source.host, target))) return;
		busy = true;
		note = '';
		result = null;
		try {
			result = await exclusiveOperation('zone/' + zone.zone_id + '/' + zone.instance_id,
				() => api.zoneMove(zone.zone, zone.instance_id, { target }));
			note = moveOutcome(result);
		} catch (e) {
			note = operationError(e);
			if (e instanceof ApiError && typeof (e.body as ZoneMoveResult | null)?.ok === 'boolean') result = e.body as ZoneMoveResult;
		} finally { await refresh(); busy = false; }
	}
</script>
<div class="panel">
	<h2>Move {zoneText(zone)}</h2>
	<label>Move {zoneText(zone)} to
		<select bind:value={target} disabled={busy || disabled}>
			<option value="">Select host</option>
			{#each eligible as h (h.host)}<option value={h.host}>{h.host}</option>{/each}
		</select>
	</label>
	<button onclick={move} disabled={busy || disabled || !eligible.some(h => h.host === target)}>{busy ? 'Moving…' : 'Move'}</button>
	{#if note}<p role="status">{note}</p>{/if}
	{#if result}
		<p>Zone {result.zone ?? zone.zone}@{result.instance ?? zone.instance_id} · On {result.on} · Move ID {result.move_id ?? '—'}</p>
		<p>{result.source ?? source.host} → {result.target ?? target} · Mode {result.mode ?? '—'} · Epoch {result.epoch ?? '—'}</p>
		<p>Freeze {result.freeze_ms ?? '—'} ms · Budget {result.budget_ms ?? '—'} ms · Players {result.players ?? '—'} · Forwarded {result.forwarded ?? '—'}</p>
		{#if result.target_ready}
			<p>Target digest {result.target_ready.digest} · Apply {result.target_ready.apply_ms} ms · Fidelity {result.target_ready.fidelity_ok ? 'OK' : 'mismatch'} · {result.target_ready.fidelity}</p>
		{/if}
		{#if result.timings}
			<details><summary>Step timings</summary>
				{#each Object.entries(result.timings) as [step, ms]}<p>{step}: {ms} ms</p>{/each}
			</details>
		{/if}
	{/if}
	<button disabled={busy} onclick={close}>Close</button>
</div>
