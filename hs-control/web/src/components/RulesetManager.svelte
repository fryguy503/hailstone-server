<script lang="ts">
	import { api, can } from '../lib/state.svelte';
	import { ruleProblem } from '../lib/runtimeRules';
	import { ruleSetChange, setProtected, type RulesetDetail, type EffectiveRule, type SwitchPreview } from '../lib/storedRules';

	let { active }: { active?: number } = $props();
	let detail = $state.raw<RulesetDetail | null>(null);
	let selected = $state<number | undefined>();
	let search = $state('');
	let offset = $state(0);
	const pageSize = 50;
	let busy = $state(false);
	let error = $state('');
	let note = $state('');
	let editing = $state<EffectiveRule | null>(null);
	let editValue = $state('');
	let editReason = $state('');
	const editProblem = $derived(editing ? ruleProblem(editing.type, editValue) : '');
	let preview = $state.raw<SwitchPreview | null>(null);
	let typedName = $state('');
	let switchReason = $state('');
	const current = $derived(detail?.sets.find(set => set.id === selected));
	const rows = $derived(detail?.rows.filter(row =>
		(row.name + ' ' + row.notes).toLowerCase().includes(search.toLowerCase())) ?? []);
	const manage = $derived(can('rules.read') && can('cluster.manage') && active !== undefined);

	async function load(id?: number) {
		if (busy) return;
		busy = true;
		error = '';
		preview = null;
		editing = null;
		try {
			const response = await api.call<RulesetDetail>('GET rule-sets', { query: id === undefined ? {} : { id: String(id) } });
			detail = response;
			selected = response.id;
			offset = 0;
		} catch (e) {
			detail = null;
			error = e instanceof Error ? e.message : 'Rulesets unavailable.';
		} finally { busy = false; }
	}

	async function write(body: Record<string, unknown>, route: 'POST rules' | 'POST rule-sets') {
		busy = true;
		error = note = '';
		try {
			const result = await api.call<{ id?: number; message: string }>(route, { body });
			note = result.message;
			busy = false;
			await load(body.action === 'delete' ? undefined : result.id ?? selected);
		} catch (e) {
			error = e instanceof Error ? e.message : 'Save failed. Refresh before retrying.';
		} finally { busy = false; }
	}

	function beginEdit(row: EffectiveRule) {
		if (!manage || !current || busy) return;
		editing = row;
		editValue = row.override ?? row.value;
		if (row.type === 'bool') editValue = row.value;
		editReason = '';
		error = '';
	}

	async function saveEdit() {
		if (!manage || !current || !editing || busy || editProblem || !editReason.trim()) return;
		if (!confirm(`Store an override for ${editing.name} in ${current.name}? Running rules change after reload or restart.`)) return;
		await write({ ...ruleSetChange(current.id, editing, editValue, editReason), set_name: current.name }, 'POST rules');
	}

	async function resetRule(row: EffectiveRule) {
		if (!manage || !current || busy) return;
		if (!confirm(`Remove the override for ${row.name}? The inherited value will apply after reload or restart.`)) return;
		const reason = prompt('Reason for changing this rule');
		if (!reason?.trim()) return;
		await write({ ...ruleSetChange(current.id, row, null, reason), set_name: current.name }, 'POST rules');
	}

	async function manageSet(action: 'create' | 'copy' | 'rename' | 'delete') {
		if (!manage || busy || (action !== 'create' && !current)) return;
		const name = action === 'delete' ? undefined : prompt('Ruleset name', action === 'rename' ? current?.name : '');
		if (action !== 'delete' && !name?.trim()) return;
		if (action === 'delete' && !confirm(`Delete ${current?.name} and all its overrides?`)) return;
		const reason = prompt('Reason for changing the ruleset');
		if (!reason?.trim()) return;
		await write({ action, id: selected, before: current?.name, name, reason: reason.trim() }, 'POST rule-sets');
	}

	async function previewSwitch() {
		if (!manage || !current || busy) return;
		busy = true;
		error = '';
		typedName = switchReason = '';
		try {
			preview = await api.call<SwitchPreview>('POST rule-sets', { body: { action: 'preview', id: current.id } });
		} catch (e) { error = e instanceof Error ? e.message : 'Preview unavailable.'; }
		finally { busy = false; }
	}

	async function switchSet() {
		if (!preview || typedName !== preview.name || !switchReason.trim() || busy) return;
		await write({ action: 'switch', id: preview.id, before: preview.name, name: typedName,
			from: preview.from, changes: preview.changes, reason: switchReason.trim() }, 'POST rule-sets');
	}

</script>

<details class="panel" ontoggle={e => { if (e.currentTarget.open && !detail) void load(); }}>
	<summary>Manage rulesets</summary>
	<section aria-label="Ruleset management">
	<h2>Rulesets</h2>
	<p>Stored effective values include the default ruleset and compiled defaults. Zones can overlay their own ruleset.</p>
	<div class="row">
		<label>Ruleset
			<select value={selected} disabled={busy} onchange={e => load(Number(e.currentTarget.value))}>
				{#each detail?.sets ?? [] as set}
					<option value={set.id}>{set.name} (#{set.id}){set.id === detail?.configured ? ' · Configured active' : ''}{set.id === active ? ' · Running in World' : ''}</option>
				{/each}
			</select>
		</label>
		<button disabled={busy} onclick={() => load(selected)}>Refresh rulesets</button>
		{#if manage}
			<button disabled={busy} onclick={() => manageSet('create')}>Create empty</button>
			<button disabled={busy || !current} onclick={() => manageSet('copy')}>Copy</button>
			<button disabled={busy || !current || setProtected(current, detail?.configured, active)} onclick={() => manageSet('rename')}>Rename</button>
			<button disabled={busy || !current || setProtected(current, detail?.configured, active)} onclick={() => manageSet('delete')}>Delete</button>
			<button disabled={busy || !current || current.id === detail?.configured} onclick={previewSwitch}>Preview switch</button>
		{/if}
	</div>
	{#if error}<p class="error" role="alert">{error}</p>{/if}
	{#if note}<p role="status">{note}</p>{/if}
	{#if preview}
		<form onsubmit={e => { e.preventDefault(); void switchSet(); }}>
			<h3>Switch to {preview.name}</h3>
			<p>{preview.count} global stored effective rules would change. Zone overrides may differ.</p>
			<p>Restart World, UCS and QueryServ. Restart zone hosts or refresh Variables and reload Rules in zones. Restarts can disconnect players. Use <a href="#/cluster">Cluster → Server reloads</a>.</p>
			<table><thead><tr><th>Rule</th><th>Before</th><th>After</th></tr></thead><tbody>
				{#each preview.changes as change}
					<tr><td>{change.name}{change.restart ? ' · Restart required' : ''}</td><td>{change.before}</td><td>{change.after}</td></tr>
				{/each}
			</tbody></table>
			<label>Type ruleset name <input bind:value={typedName} disabled={busy} /></label>
			<label>Reason <input bind:value={switchReason} maxlength="200" disabled={busy} /></label>
			<button disabled={busy || typedName !== preview.name || !switchReason.trim()}>Switch configured ruleset</button>
			<button type="button" disabled={busy} onclick={() => preview = null}>Cancel</button>
		</form>
	{/if}
	{#if editing}
		<form class="panel" aria-label="Edit ruleset override" onsubmit={e => { e.preventDefault(); void saveEdit(); }}>
			<h3>{editing.name} in {current?.name}</h3>
			<label>Override value ({editing.type})
				{#if editing.type === 'bool'}
					<select bind:value={editValue} disabled={busy}><option value="true">true</option><option value="false">false</option></select>
				{:else if editing.type === 'string'}
					<textarea bind:value={editValue} maxlength="65535" rows="4" disabled={busy}></textarea>
				{:else}
					<input bind:value={editValue} maxlength="48" disabled={busy} />
				{/if}
			</label>
			<label>Reason <input bind:value={editReason} maxlength="200" disabled={busy} /></label>
			{#if editProblem}<p class="error" role="alert">{editProblem}</p>{/if}
			<button disabled={busy || !!editProblem || !editReason.trim() || editValue === editing.override}>Save override</button>
			<button type="button" disabled={busy} onclick={() => editing = null}>Cancel</button>
		</form>
	{/if}
	{#if detail}
		<label>Find rule <input type="search" bind:value={search} oninput={() => offset = 0} /></label>
		<table><thead><tr><th>Rule</th><th>Effective value</th><th>Source</th><th>Stored override</th><th>Action</th></tr></thead><tbody>
			{#each rows.slice(offset, offset + pageSize) as row}
				<tr><td title={row.notes}>{row.name}{row.restart ? ' · Restart required' : ''}</td><td>{row.value}</td><td>{row.source}</td>
					<td>{row.overridden ? row.override ?? 'Hidden' : '—'}</td>
					<td>{#if manage}
						{#if !row.overridden || row.override !== null}<button aria-label={'Edit ruleset override ' + row.name} disabled={busy} onclick={() => beginEdit(row)}>{row.overridden ? 'Edit' : 'Add override'}</button>{/if}
						{#if row.overridden && (row.override !== null || row.before_digest)}<button aria-label={'Reset ruleset override ' + row.name} disabled={busy} onclick={() => resetRule(row)}>Reset</button>{/if}
					{/if}</td></tr>
			{/each}
		</tbody></table>
		<div class="row">
			<button disabled={busy || offset === 0} onclick={() => offset -= pageSize}>Previous rules</button>
			<span>{rows.length} matching rules · Page {offset / pageSize + 1}</span>
			<button disabled={busy || offset + pageSize >= rows.length} onclick={() => offset += pageSize}>Next rules</button>
		</div>
	{/if}
</section>
</details>
