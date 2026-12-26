<script lang="ts">
	import { searchFields, spellClassOptions, statOptions, type SearchValues } from '../lib/contentSearch';

	let { table, values = $bindable() }: { table: string; values: SearchValues } = $props();
	let effectQuery = $state('');
	const fields = $derived(searchFields(table));
</script>

<fieldset class="search-fields">
	<legend>{table === 'items' ? 'Item properties' : 'Spell properties'}</legend>
	{#if table === 'spells_new'}
		<label>Spell class
			<select bind:value={values.spellClass}>
				<option value="">All classes</option>
				{#each Object.entries(spellClassOptions) as [value, label]}<option {value}>{label}</option>{/each}
			</select>
		</label>
		<label>Min spell level <input inputmode="numeric" bind:value={values.levelMin} placeholder="1" /></label>
		<label>Max spell level <input inputmode="numeric" bind:value={values.levelMax} placeholder="254" /></label>
	{/if}
	{#each fields as field (field.key)}
		{#if field.key === 'effectid'}
			<label>Find spell effect <input bind:value={effectQuery} placeholder="Name or ID" /></label>
		{/if}
		<label>{field.label}
			{#if field.options}
				<select bind:value={values[field.key]}>
					<option value="">Any</option>
					{#each Object.entries(field.options) as [value, label]}
						{#if field.key !== 'effectid' || value === values[field.key] || (value + ' ' + label).toLowerCase().includes(effectQuery.toLowerCase())}
							<option {value}>{label}{field.key === 'effectid' ? ' (' + value + ')' : ''}</option>
						{/if}
					{/each}
				</select>
			{:else}
				<input inputmode="numeric" bind:value={values[field.key]} />
			{/if}
		</label>
	{/each}
	{#if table === 'items'}
		<label>Stat
			<select bind:value={values.stat}>
				<option value="">Any stat</option>
				{#each Object.entries(statOptions) as [value, label]}<option {value}>{label}</option>{/each}
			</select>
		</label>
		<label>Min selected stat <input inputmode="numeric" bind:value={values.statMin} /></label>
	{/if}
	<p class="muted">Choose up to eight comparisons. Each range uses up to two.{#if table === 'items'} Deity matches an explicit restriction or unrestricted items.{:else} Polarity uses the stored spell flag.{/if}</p>
</fieldset>

<style>
	.search-fields { width: 100%; display: grid; grid-template-columns: repeat(auto-fit, minmax(12rem, 1fr)); gap: .5rem 1rem; }
	label { display: flex; flex-direction: column; min-width: 0; }
	input, select { min-width: 0; width: 100%; box-sizing: border-box; }
	p { grid-column: 1 / -1; margin: 0; }
</style>
