<script lang="ts">
	import { api } from '../lib/state.svelte';
	import { controlProcess, criticalProcess, processActions, processConfirm, processOutcome, operationError, exclusiveOperation, type ProcessAction, type ProcessTarget } from '../lib/clusterOps';
	let { process, disabled = false }: { process: ProcessTarget; disabled?: boolean } = $props();
	let busy = $state(false);
	let note = $state('');
	async function act(action: ProcessAction) {
		if (busy || disabled) return;
		const target = { ...process };
		const message = processConfirm(target, action);
		if (action !== 'start' && criticalProcess(target)) {
			if (prompt(message + '\nType the process name to confirm.') !== target.name) return;
		} else if (!confirm(message)) return;
		busy = true;
		note = '';
		try {
			const result = await exclusiveOperation('process/' + target.node + '/' + target.name,
				() => api.processAction(target.node, target.name, action, action === 'stop' && controlProcess(target)));
			note = processOutcome(target.name, result);
		} catch (e) { note = operationError(e); }
		finally { busy = false; }
	}
</script>
{#each processActions(process) as action}
	<button disabled={busy || disabled} onclick={() => act(action)} aria-label={action + ' ' + process.name + ' on ' + process.node}>{action}</button>
{/each}
{#if busy}<span role="status">Working…</span>{/if}
{#if note}<div role="status">{note}</div>{/if}
