<script lang="ts">
	import { onMount } from 'svelte';
	import { api, can } from '../lib/state.svelte';
	import { errorText } from '../lib/format';
	import { abortRollConfirm, exclusiveOperation, operationError, rollConfirm, rollOutcome, visiblePoll } from '../lib/clusterOps';
	import type { HostRollResult, HostRollRequest } from '../lib/api-types';
	let result = $state<HostRollResult | null>(null);
	let error = $state('');
	let note = $state('');
	let busy = $state(false);
	let revision = 0;
	let release = $state('');
	let hosts = $state('');
	let deadline = $state<number | undefined>(900);
	let parallel = $state<number | undefined>(2);
	let timeout = $state<number | undefined>(180);
	let mode = $state<'shadow' | 'bytes'>('shadow');
	let cold = $state(false);
	const running = $derived(result?.state === 'running' || result?.state === 'aborting');
	onMount(() => visiblePoll(async () => {
		const ticket = revision;
		try {
			const current = await api.hostRoll();
			if (ticket === revision && !busy) { result = current; error = ''; }
		} catch (e) { if (ticket === revision) error = errorText(e); }
	}));
	async function run(abort: boolean) {
		if (busy || (abort ? result?.state !== 'running' : running || !release.trim())) return;
		const body: HostRollRequest = { release: release.trim(), hosts: hosts.split(',').map(h => h.trim()).filter(Boolean),
			deadline_s: deadline, parallel_moves: parallel, start_timeout_s: timeout, mode, cold_ok: cold };
		const message = cold ? rollConfirm.replace('If a zone cannot move, the roll stops and the old host is undrained.',
			'Players in zones that cannot move will be disconnected at the drain deadline.') : rollConfirm;
		if (!confirm(abort ? abortRollConfirm : `${message} Release ${body.release}, hosts ${body.hosts?.join(', ') || 'all eligible hosts'}.`)) return;
		busy = true;
		revision++;
		note = '';
		try {
			result = await exclusiveOperation('host-roll', () => abort ? api.abortHostRoll() : api.startHostRoll(body));
			note = abort ? 'Abort requested.' : 'Roll accepted.';
		} catch (e) { note = operationError(e); }
		finally { busy = false; revision++; }
	}
</script>
<div class="panel">
	<h2>Rolling host replacement</h2>
	{#if error}<p class="error">{error}</p>{/if}
	{#if can('cluster.manage') && can('deploy.run')}
		<form onsubmit={(e) => { e.preventDefault(); void run(false); }}>
			<label>Release <input bind:value={release} required minlength="7" maxlength="64" pattern="[0-9a-zT-]+" /></label>
			<label>Hosts (comma-separated; blank for all eligible hosts) <input bind:value={hosts} /></label>
			<label>Drain deadline (seconds) <input type="number" bind:value={deadline} min="60" max="86400" required /></label>
			<label>Parallel moves <input type="number" bind:value={parallel} min="1" max="8" required /></label>
			<label>Start timeout (seconds) <input type="number" bind:value={timeout} min="10" max="3600" required /></label>
			<label>Move mode <select bind:value={mode}><option value="shadow">Shadow</option><option value="bytes">Bytes</option></select></label>
			<label><input type="checkbox" bind:checked={cold} /> Disconnect players in zones that cannot move at the drain deadline</label>
			<button disabled={busy || running || !result || !!error}>Start roll</button>
		</form>
	{/if}
	{#if can('cluster.manage') && result?.state === 'running'}
		<button onclick={() => run(true)} disabled={busy}>Abort roll</button>
	{/if}
	{#if busy}<p role="status">Sending request…</p>{/if}
	{#if note}<p role="status">{note}</p>{/if}
	{#if result}
		<p>{rollOutcome(result)}</p>
		{#each result.pairs ?? [] as pair}
			<p>{pair.r_host} → {pair.t_host} · {pair.phase} · {pair.moved} moved, {pair.left} left · {pair.message}</p>
			<ul>
				{#each pair.zones as z}
					<li>{z.zone}@{z.instance_id}: {z.moved ? 'moved, frozen ' + z.freeze_ms + ' ms' : z.left ? 'not moved: ' + z.error : z.in_flight ? 'moving' : 'waiting'}</li>
				{/each}
			</ul>
		{/each}
	{/if}
</div>
