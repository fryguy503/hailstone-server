<script lang="ts">
	import { untrack } from 'svelte';
	import { classes } from '../lib/definitions';
	import { api, app } from '../lib/state.svelte';
	import { href } from '../lib/router';
	import { errorText, when } from '../lib/format';
	import { positiveId, guildPageSize, rankHasPermission } from '../lib/playerSupport';

	type Guild = {id: number; name: string; leader_id: number; leader_name: string};
	type Member = {id: number; name: string; level: number; class: number; rank: number; last_login: number | null; total_tribute: number; tribute_enable: boolean};
	type Detail = Guild & {motd: string; tribute: number; favor: number; bank_count: number; members: Member[];
		active_tribute: {id_1: number; tier_1: number; id_2: number; tier_2: number; time_remaining: number; enabled: boolean} | null;
		ranks: {rank: number; title: string}[]; permissions: {id: number; name: string; mask: number}[]; more: boolean};
	let query = $state('');
	let search = $state('');
	let guilds = $state<Guild[]>([]);
	let detail = $state<Detail | null>(null);
	let offset = $state(0);
	let more = $state(false);
	let busy = $state(false);
	let error = $state('');
	let request = 0;
	const id = $derived(positiveId(app.route.query.id));

	async function load(guild: number, start: number, q: string) {
		const seq = ++request;
		busy = true;
		error = '';
		detail = null;
		guilds = [];
		offset = start;
		more = false;
		try {
			if (guild) {
				const result = await api.call<Detail>('GET guilds/detail', {query: {id: guild, offset: start}});
				if (seq !== request) return;
				detail = result;
				more = result.more;
			} else {
				const result = await api.call<{guilds: Guild[]; more: boolean}>('GET guilds', {query: {q, offset: start}});
				if (seq !== request) return;
				guilds = result.guilds;
				more = result.more;
			}
		} catch (e) { if (seq === request) error = errorText(e); }
		finally { if (seq === request) busy = false; }
	}
	$effect(() => { const guild = id; untrack(() => { void load(guild, 0, search); }); });
	function playerLink(member: Member) {
		return href('/players', {character: member.id, q: member.name});
	}
</script>

<h1>Guilds</h1>
{#if id}
	<p><a href={href('/guilds')}>All guilds</a></p>
{:else}
	<form class="row panel" onsubmit={e => { e.preventDefault(); search = query.trim(); void load(0, 0, search); }}>
		<label>Guild name <input type="search" maxlength="128" bind:value={query} /></label>
		<button disabled={busy}>Search</button>
	</form>
{/if}
{#if error}<p class="error" role="alert">{error}</p>{/if}
{#if busy}<p role="status">Loading guild records…</p>
{:else if detail}
	<h2>{detail.name}</h2>
	<p>Leader {detail.leader_name || 'Unknown'} (#{detail.leader_id}) · Bank rows {detail.bank_count} · Tribute {detail.tribute} · Favor {detail.favor}</p>
	{#if detail.active_tribute}
		<p>Tribute benefits {detail.active_tribute.enabled ? 'enabled' : 'disabled'} ·
			#{detail.active_tribute.id_1} (tier {detail.active_tribute.tier_1}) ·
			#{detail.active_tribute.id_2} (tier {detail.active_tribute.tier_2}) ·
			{Math.ceil(detail.active_tribute.time_remaining / 1000)} seconds saved remaining</p>
	{/if}
	{#if detail.motd}<p>Message of the day: {detail.motd}</p>{/if}
	<h3>Members</h3>
	<table>
		<thead><tr><th>Character</th><th>Level</th><th>Class</th><th>Rank</th><th>Last login</th><th>Tribute</th></tr></thead>
		<tbody>
			{#each detail.members as member}
				<tr><td><a href={playerLink(member)}>{member.name || '#' + member.id}</a></td><td>{member.level}</td><td>{classes[member.class - 1] || member.class}</td>
					<td>{detail.ranks.find(r => r.rank === member.rank)?.title || member.rank}</td>
					<td>{when(member.last_login) || '—'}</td><td>{member.total_tribute} ({member.tribute_enable ? 'enabled' : 'disabled'})</td></tr>
			{:else}<tr><td colspan="6">No members.</td></tr>{/each}
		</tbody>
	</table>
	<h3>Ranks and permissions</h3>
	<table>
		<thead><tr><th>Permission</th>{#each detail.ranks as rank}<th>{rank.title}</th>{/each}</tr></thead>
		<tbody>{#each detail.permissions as permission}
			<tr><td>{permission.name}</td>{#each detail.ranks as rank}<td>{rankHasPermission(permission.mask, rank.rank) ? 'Yes' : 'No'}</td>{/each}</tr>
		{/each}</tbody>
	</table>
{:else if !id}
	<table>
		<thead><tr><th>Guild</th><th>Leader</th></tr></thead>
		<tbody>{#each guilds as guild}
			<tr><td><a href={href('/guilds', {id: guild.id})}>{guild.name}</a></td><td>{guild.leader_name || '#' + guild.leader_id}</td></tr>
		{:else}<tr><td colspan="2">No matching guilds.</td></tr>{/each}</tbody>
	</table>
{/if}
<div class="row">
	<button disabled={busy || !offset} onclick={() => load(id, offset - guildPageSize, search)}>Previous</button>
	Page {offset / guildPageSize + 1}
	<button disabled={busy || !more} onclick={() => load(id, offset + guildPageSize, search)}>Next</button>
</div>
