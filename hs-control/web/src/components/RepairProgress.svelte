<script lang="ts">
	import { api } from '../lib/state.svelte';
	import { errorText } from '../lib/format';
	import { validReason } from '../lib/definitions';
	import { formatProgressJson, progressExpiry } from '../lib/repairProgress';

	type Row = { key: string; value: string | null; expires: string | null; id?: string; npcid?: string; zoneid?: string };
	let { character }: { character: number } = $props();
	let buckets = $state<Row[]>([]);
	let globals = $state<Row[]>([]);
	let mode = $state<'bucket' | 'global'>('bucket');
	let expected = $state.raw<Row | null>(null);
	let key = $state('');
	let value = $state('');
	let expiry = $state('0');
	let permanent = $state(true);
	let npc = $state<number | undefined>(0);
	let zone = $state<number | undefined>(0);
	let reason = $state('');
	let wasJson = $state(false);
	let busy = $state(false);
	let error = $state('');
	let message = $state('');

	const invalidJson = $derived(wasJson && formatProgressJson(value) === null);

	function select(kind: 'bucket' | 'global', row: Row | null) {
		mode = kind;
		expected = row ? { ...row } : null;
		key = row?.key ?? '';
		const original = row?.value ?? '';
		const pretty = formatProgressJson(original);
		wasJson = pretty !== null;
		value = pretty ?? original;
		expiry = row?.expires ?? '0';
		permanent = kind === 'global' ? !row || row.expires === null : !row || row.expires === '0';
		npc = Number(row?.npcid ?? 0);
		zone = Number(row?.zoneid ?? 0);
		reason = '';
	}

	async function refresh() {
		busy = true;
		error = '';
		try {
			const rows = await api.call<{ buckets: Row[]; globals: Row[] }>('GET repair/progress', { query: { character } });
			buckets = rows.buckets;
			globals = rows.globals;
			select(mode, null);
		} catch (e) { error = errorText(e); }
		finally { busy = false; }
	}

	$effect(() => { void character; void refresh(); });

	async function save(remove: boolean) {
		if (busy || !key || !validReason(reason) || (remove && !expected)) return;
		const expires = progressExpiry(mode, permanent, expiry);
		const warning = invalidJson && !remove ? ' The saved value will no longer be valid JSON.' : '';
		if (!confirm(`${remove ? 'Delete' : expected ? 'Update' : 'Create'} ${mode} "${key}" for character #${character}?${warning} The character must stay logged out. Wrong values can break quests.`)) return;
		busy = true;
		error = message = '';
		try {
			const answer = await api.call<{ message: string }>(`POST repair/${mode}/${remove ? 'delete' : 'set'}`, {
				body: { character, key, expected, reason: reason.trim(),
					...(mode === 'global' ? { npcid: npc, zoneid: zone } : {}),
					...(remove ? {} : { value: expected && expected.value !== null && formatProgressJson(expected.value) === value ? expected.value : value, expires }) },
			});
			message = answer.message;
			await refresh();
		} catch (e) { error = errorText(e); }
		finally { busy = false; }
	}
</script>

<section class="panel">
	<h3>Quest progress for character #{character}</h3>
	<p>Keep the character logged out. Wrong values can break quests.</p>
	{#if error}<p role="alert" class="error">{error}</p>{/if}
	{#if message}<p role="status">{message}</p>{/if}
	<button disabled={busy} onclick={refresh}>Refresh quest progress</button>
	<h4>Character buckets</h4>
	<button disabled={busy} onclick={() => select('bucket', null)}>New bucket</button>
	<ul>
		{#each buckets as row (row.id)}
			<li><button disabled={busy} onclick={() => select('bucket', row)}>{row.key}</button> (expiry {row.expires === '0' ? 'never' : row.expires})</li>
		{/each}
	</ul>
	<h4>Character quest globals</h4>
	<button disabled={busy} onclick={() => select('global', null)}>New global</button>
	<ul>
		{#each globals as row (`${row.npcid}/${row.zoneid}/${row.key}`)}
			<li><button disabled={busy} onclick={() => select('global', row)}>{row.key} (NPC {row.npcid}, zone {row.zoneid})</button>
				(expiry {row.expires === null ? 'never' : row.expires === '0' ? 'expired' : row.expires})</li>
		{/each}
	</ul>
	<form class="panel" onsubmit={(e) => { e.preventDefault(); void save(false); }}>
		<h4>{expected ? 'Edit' : 'Create'} {mode}</h4>
		<label>Key <input bind:value={key} disabled={busy || expected !== null} /></label>
		{#if mode === 'global'}
			<label>NPC ID <input type="number" min="0" bind:value={npc} disabled={busy || expected !== null} /></label>
			<label>Zone ID <input type="number" min="0" bind:value={zone} disabled={busy || expected !== null} /></label>
		{/if}
		<label>Value <textarea rows="6" bind:value={value} disabled={busy}></textarea></label>
		{#if invalidJson}<p role="status">This was JSON. The new value is invalid JSON and may break quests.</p>{/if}
		<label><input type="checkbox" bind:checked={permanent} disabled={busy} /> Never expires</label>
		<label>Expiry (Unix seconds) <input bind:value={expiry} disabled={busy || permanent} /></label>
		<label>Reason <input bind:value={reason} disabled={busy} /></label>
		<button disabled={busy || !key || !validReason(reason)}>Save {mode}</button>
		{#if expected}<button type="button" disabled={busy || !validReason(reason)} onclick={() => save(true)}>Delete {mode}</button>{/if}
	</form>
</section>
