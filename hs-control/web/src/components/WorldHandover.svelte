<script lang="ts">
	import { api } from '../lib/state.svelte';
	import { ApiError } from '../lib/api';
	import { exclusiveOperation, handoverConfirm, handoverOutcome, operationError } from '../lib/clusterOps';
	import type { WorldHandoverResult } from '../lib/api-types';
	let busy = $state(false);
	let note = $state('');
	let result = $state<WorldHandoverResult | null>(null);
	async function handover() {
		if (busy || !confirm(handoverConfirm)) return;
		busy = true;
		note = '';
		result = null;
		try {
			result = await exclusiveOperation('world/handover', () => api.worldHandover({}));
			note = handoverOutcome(result);
		} catch (e) {
			note = operationError(e);
			if (e instanceof ApiError && (e.body as WorldHandoverResult | null)?.result) result = e.body as WorldHandoverResult;
		} finally { busy = false; }
	}
</script>
<div class="panel">
	<h2>World handover</h2>
	<p>Requires a ready standby world. The server can start a configured standby and refuses the handover if none is available.</p>
	<button disabled={busy} onclick={handover}>{busy ? 'Handing over…' : 'Hand over World'}</button>
	{#if note}<p role="status">{note}</p>{/if}
	{#if result}
		<p>Leader {result.old_leader || 'unknown'} → {result.new_leader ?? 'unknown'} · Build {result.new_build ?? 'unknown'}</p>
		<p>Standby started {result.standby_started ?? '—'} · Standbys stopped {result.standbys_stopped.join(', ') || 'none'}</p>
		<p>Standby ready {result.standby_ready_ms ?? '—'} ms · Handover reply {result.handover_reply_ms ?? '—'} ms · Leader {result.leader_ms ?? '—'} ms · Serving {result.serving_ms ?? '—'} ms</p>
		<p>Target {result.target_ms} ms · {result.within_target ? 'Within target' : 'Target not confirmed'} · Hosts {result.hosts ?? 'unknown'}</p>
		{#if result.restarted.length}<p>Restarted {result.restarted.join(', ')}</p>{/if}
		{#each result.errors as error}<p class="warn">{error}</p>{/each}
		{#each result.steps as step}<p class="muted">{step}</p>{/each}
	{/if}
</div>
