<script lang="ts">
	import { onMount } from 'svelte';
	import { api } from '../lib/state.svelte';
	import { errorText, when } from '../lib/format';
	import { visiblePoll } from '../lib/clusterOps';
	import type { ClusterIncident } from '../lib/api-types';
	let incidents = $state<ClusterIncident[] | null>(null);
	let error = $state('');
	onMount(() => visiblePoll(async () => {
		try { incidents = (await api.clusterIncidents()).incidents; error = ''; }
		catch (e) { error = errorText(e); }
	}, 10000));
</script>
<h2>Cluster incidents</h2>
{#if error}<p class="error">{error}</p>{/if}
{#if incidents}
	<table>
		<thead><tr><th>Time</th><th>Zone ID / instance</th><th>Host</th><th>Kind</th><th>Sequence</th><th>Details</th></tr></thead>
		<tbody>
			{#each incidents as incident}
				<tr><td>{when(incident.at_ms / 1000)}</td><td>{incident.zone_id}@{incident.instance_id}</td>
					<td>{incident.host}</td><td>{incident.kind}</td><td>{incident.seq}</td>
					<td>{incident.note} {incident.signal ?? ''} {incident.thread ?? ''} {incident.build ?? ''}</td></tr>
			{:else}<tr><td colspan="6">No incidents reported.</td></tr>{/each}
		</tbody>
	</table>
{/if}
