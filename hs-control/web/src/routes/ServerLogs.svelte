<script lang="ts">
	import { onMount, onDestroy } from 'svelte';
	import { api } from '../lib/state.svelte';
	import { bytes, when, errorText } from '../lib/format';
	import { logLevel } from '../lib/localLogs';
	import { mergeLines, olderOffset, readLimit, visibleLogs } from '../lib/serverLogs';
	import type { ServerLog, ServerLine, ServerLogPage } from '../lib/serverLogs';

	let files = $state<ServerLog[]>([]);
	let filter = $state('');
	let selected = $state<ServerLog>();
	let query = $state('');
	let searching = $state(false);
	let follow = $state(false);
	let busy = $state(false);
	let issue = $state('');
	let rotated = $state(false);
	let lines = $state<ServerLine[]>([]);
	let start = $state(0);
	let next = $state(0);
	let size = $state(0);
	let viewer = $state<HTMLDivElement>();
	let task: AbortController | undefined;
	let inventory: AbortController | undefined;
	let timer: ReturnType<typeof setInterval>;
	const visible = $derived(visibleLogs(files, filter));

	async function refresh() {
		inventory?.abort();
		const request = inventory = new AbortController();
		try {
			const result = await api.call<{ files: ServerLog[] }>('GET server-logs', { signal: request.signal });
			if (!request.signal.aborted) files = result.files;
		} catch (e) {
			if (!request.signal.aborted) issue = errorText(e);
		}
	}

	function stop() {
		task?.abort();
		busy = false;
	}

	async function load(mode: 'tail' | 'older' | 'follow' | 'search') {
		if (!selected || busy) return;
		const request = task = new AbortController();
		const file = selected.id;
		busy = true;
		issue = '';
		try {
			const result = await api.call<ServerLogPage>('GET server-logs/read', {
				query: { file, limit: readLimit, offset: mode === 'older' ? olderOffset(start) :
					mode === 'follow' ? next : undefined, q: mode === 'search' ? query : undefined },
				signal: request.signal
			});
			if (request.signal.aborted) return;
			if (result.rotated || (mode === 'follow' && result.size < size)) {
				rotated = true;
				lines = [];
				start = next = size = 0;
				busy = false;
				if (mode !== 'tail') void load('tail');
				return;
			}
			size = result.size;
			if (mode === 'older') {
				lines = mergeLines(lines, result.lines, true);
				start = result.start;
			} else if (mode === 'follow') {
				lines = mergeLines(lines, result.lines);
				next = result.next;
				start = lines[0]?.offset ?? Math.min(start, result.start);
			} else {
				lines = result.lines;
				start = result.start;
				next = result.next;
			}
			if (mode === 'tail' || mode === 'follow') {
				requestAnimationFrame(() => { if (!request.signal.aborted && viewer) viewer.scrollTop = viewer.scrollHeight; });
			}
		} catch (e) {
			if (!request.signal.aborted) {
				issue = errorText(e);
				follow = false;
			}
		} finally {
			if (task === request) busy = false;
		}
	}

	function select(file: ServerLog) {
		stop();
		selected = file;
		lines = [];
		query = '';
		searching = follow = rotated = false;
		start = next = size = 0;
		void load('tail');
	}

	function search() {
		stop();
		follow = false;
		searching = !!query.trim();
		void load(searching ? 'search' : 'tail');
	}

	onMount(() => {
		void refresh();
		timer = setInterval(() => {
			if (follow && !document.hidden && !busy) void load('follow');
		}, 2000);
	});
	onDestroy(() => {
		clearInterval(timer);
		stop();
		inventory?.abort();
	});
</script>

<h1>Server logs</h1>
<p>View logs on the machine HS Control runs on. Reading logs does not affect players.</p>
<p><a href="#/local-logs">Review local logs</a></p>
<p class="muted">Sensitive lines are masked. Review excerpts before sharing.</p>
<section class="panel" aria-label="Server log files">
	<div class="row">
		<label>File name <input type="search" bind:value={filter} /></label>
		<button onclick={refresh}>Refresh files</button>
	</div>
	<div class="scroll">
		<table aria-label="Server log files">
			<thead><tr><th>File</th><th>Size</th><th>Last modified</th><th></th></tr></thead>
			<tbody>
				{#each visible as file (file.id)}
					<tr><td>{file.name}</td><td>{bytes(file.size)}</td><td>{when(file.modified)}</td>
						<td><button aria-label={'View ' + file.name} onclick={() => select(file)}>View</button></td></tr>
				{:else}<tr><td colspan="4">No matching files.</td></tr>{/each}
			</tbody>
		</table>
	</div>
</section>
{#if issue}<p role="alert" class="error">{issue}</p>{/if}
{#if selected}
	<section class="panel" aria-label="Server log viewer">
		<h2>{selected.name}</h2>
		<form class="row" onsubmit={e => { e.preventDefault(); search(); }}>
			<label>Search log text <input type="search" bind:value={query} maxlength="128" /></label>
			<button disabled={busy}>Search</button>
			<button type="button" onclick={() => { query = ''; search(); }}>Clear search</button>
		</form>
		<div class="row">
			<label><input type="checkbox" bind:checked={follow} disabled={searching} /> Follow</label>
			<button disabled={busy || searching || start === 0} onclick={() => load('older')}>Load older</button>
			{#if busy}<span role="status">Reading…</span>{/if}
		</div>
		{#if searching}<p>Search shows the newest 500 matching lines from the last 32 MiB.</p>{/if}
		{#if rotated}<p class="warn">Log rotated or shrank. Showing the latest lines.</p>{/if}
		<div class="scroll" bind:this={viewer}>
			<table aria-label="Log lines">
				<thead><tr><th>Byte offset</th><th>Text</th></tr></thead>
				<tbody>
					{#each lines as line (line.offset)}
						<tr class={logLevel(line.text)}><td>{line.offset}</td><td><code>{line.text}</code></td></tr>
					{:else}<tr><td colspan="2">No lines to show.</td></tr>{/each}
				</tbody>
			</table>
		</div>
	</section>
{/if}

<style>
	.scroll { overflow: auto; max-height: 50vh; }
	code { white-space: pre-wrap; overflow-wrap: anywhere; }
	td { overflow-wrap: anywhere; vertical-align: top; }
</style>
