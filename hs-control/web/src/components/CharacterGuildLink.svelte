<script lang="ts">
	import { onMount } from 'svelte';
	import { api } from '../lib/state.svelte';
	import { href } from '../lib/router';
	import { errorText } from '../lib/format';

	let { character }: { character: number } = $props();
	let guild = $state<{id: number | null; name: string | null} | null>(null);
	let error = $state('');
	onMount(() => {
		void api.call<{id: number | null; name: string | null}>('GET guilds/character', {query: {character}})
			.then(result => { guild = result; })
			.catch(e => { error = errorText(e); });
	});
</script>

{#if error}<p class="error" role="alert">{error}</p>
{:else if guild?.id}<p>Guild <a href={href('/guilds', {id: guild.id})}>{guild.name || '#' + guild.id}</a></p>
{:else if guild}<p>Unguilded</p>{/if}
