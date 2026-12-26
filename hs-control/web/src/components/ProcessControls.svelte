<script lang="ts">
	// The Cluster page's process list: state and start, stop, restart. Status → Show processes adds CPU and memory.
	import ClusterProcesses from './ClusterProcesses.svelte';
	import { api } from '../lib/state.svelte';
	import { visiblePoll } from '../lib/clusterOps';
	import { errorText } from '../lib/format';
	import { samples, type NodeTable } from '../lib/zoneDashboard';

	let rows = $state.raw<ReturnType<typeof samples> | null>(null);
	let error = $state('');

	$effect(() => {
		let active = true;
		const stop = visiblePoll(async () => {
			try {
				const result = samples(await api.call<NodeTable>('GET processes'));
				if (active) { rows = result; error = ''; }
			} catch (e) { if (active) error = errorText(e); }
		}, 10000);
		return () => { active = false; stop(); };
	});
</script>

<section class="panel">
	<h2>Server processes</h2>
	<p class="muted">Processes the node agent supervises. CPU and memory are on the <a href="#/status">Status</a> page under Show processes.</p>
	{#if error}<p class="error" role="alert">{error}</p>{/if}
	{#if rows}
		<table>
			<thead><tr><th>Node</th><th>Process</th><th>State</th><th>PID</th><th>Actions</th></tr></thead>
			<tbody>
				{#each rows as row (row.node + '/' + row.name)}
					<tr><td>{row.node}</td><td>{row.name}</td><td>{row.state}</td><td>{row.pid || '—'}</td>
						<td><ClusterProcesses process={row} disabled={!!error} /></td></tr>
				{:else}<tr><td colspan="5">No connected node reports its processes.</td></tr>{/each}
			</tbody>
		</table>
	{:else if !error}<p role="status">Loading processes…</p>{/if}
</section>
