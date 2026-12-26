<script lang="ts">
	import { api, can } from '../lib/state.svelte';
	import { errorText } from '../lib/format';
	import { validReason } from '../lib/definitions';
	import { inventoryEditChange } from '../lib/repairProgress';
	import type {
		RepairItemAddAnswer,
		RepairItemRemoveAnswer,
		RepairKeyRow,
		RepairKeysAnswer,
		RepairKeysList,
	} from '../lib/api-types';

	let { character }: { character: number } = $props();
	const manage = $derived(can('players.manage'));

	// Keyring state.
	let keys = $state<RepairKeyRow[]>([]);
	let loadingKeys = $state(false);
	let keyItemId = $state<number | undefined>();
	let keyReason = $state('');

	// Remove inventory item form.
	let removeSlot = $state<number | undefined>();
	let expectedItemId = $state<number | undefined>();
	let removeReason = $state('');

	// Add inventory item form.
	let addItemId = $state<number | undefined>();
	let addCharges = $state<number | undefined>(1);
	let addReason = $state('');
	let addWhere = $state<'general' | 'bank'>('general');

	let busy = $state(false);
	let message = $state('');
	let error = $state('');

	const validChar = $derived(Number.isInteger(character) && character >= 1);
	const keyReasonOk = $derived(manage && validChar && validReason(keyReason));
	const keyAddReady = $derived(
		keyReasonOk && keyItemId !== undefined && Number.isInteger(keyItemId) && keyItemId >= 1);
	const removeReady = $derived(
		manage && validChar && validReason(removeReason) &&
		removeSlot !== undefined && Number.isInteger(removeSlot) && removeSlot >= 0 && removeSlot <= 32767 &&
		expectedItemId !== undefined && Number.isInteger(expectedItemId) && expectedItemId >= 1);
	const addReady = $derived(
		manage && validChar && validReason(addReason) &&
		addItemId !== undefined && Number.isInteger(addItemId) && addItemId >= 1 &&
		addCharges !== undefined && Number.isInteger(addCharges) && addCharges >= -1 && addCharges <= 32766);

	async function loadKeys(id: number) {
		if (!Number.isInteger(id) || id < 1) {
			keys = [];
			return;
		}
		loadingKeys = true;
		error = '';
		try {
			const res = await api.call<RepairKeysList>('GET repair/keys', { query: { character: id } });
			if (character === id) keys = res.keys;
		} catch (e) {
			if (character === id) {
				keys = [];
				error = errorText(e);
			}
		} finally {
			if (character === id) loadingKeys = false;
		}
	}

	$effect(() => {
		const id = character;
		void loadKeys(id);
	});

	async function changeKey(action: 'add' | 'remove', itemId: number) {
		if (!keyReasonOk || busy || !Number.isInteger(itemId) || itemId < 1) return;
		const verb = action === 'add' ? 'Add' : 'Remove';
		if (!confirm(`${verb} keyring item #${itemId} for offline character #${character}?`)) return;
		busy = true;
		error = message = '';
		try {
			const answer = await api.call<RepairKeysAnswer>('POST repair/keys', {
				body: { character, action, item_id: itemId, reason: keyReason.trim() },
			});
			message = answer.message;
			keyReason = '';
			if (action === 'add') keyItemId = undefined;
		} catch (e) {
			error = errorText(e);
			return;
		} finally {
			busy = false;
		}
		await loadKeys(character);
	}

	async function removeItem() {
		if (!removeReady || busy || removeSlot === undefined || expectedItemId === undefined) return;
		if (!confirm(`Remove item #${expectedItemId} from slot ${removeSlot} of offline character #${character}?`)) return;
		busy = true;
		error = message = '';
		try {
			const answer = await api.call<RepairItemRemoveAnswer>('POST repair/item/remove', {
				body: {
					character,
					slot: removeSlot,
					expected_item_id: expectedItemId,
					reason: removeReason.trim(),
				},
			});
			message = answer.message;
			removeReason = '';
		} catch (e) {
			error = errorText(e);
		} finally {
			busy = false;
		}
	}

	async function addItem() {
		if (!addReady || busy || addItemId === undefined || addCharges === undefined) return;
		if (!confirm(`Add item #${addItemId} (charges ${addCharges}) to the first empty ${addWhere === 'bank' ? 'personal bank' : 'general inventory'} slot of character #${character}? They must stay logged out.`)) return;
		busy = true;
		error = message = '';
		try {
			const answer = await api.call<RepairItemAddAnswer>('POST repair/item/add', {
				body: {
					character,
					item_id: addItemId,
					charges: addCharges,
					where: addWhere,
					reason: addReason.trim(),
				},
			});
			message = answer.message;
			addReason = '';
		} catch (e) {
			error = errorText(e);
		} finally {
			busy = false;
		}
	}

	type InventoryRow = Record<string, string | null>;
	const augmentFields = ['augment_one', 'augment_two', 'augment_three', 'augment_four', 'augment_five', 'augment_six'];
	let editSlot = $state<number | undefined>();
	let expected = $state.raw<InventoryRow | null>(null);
	let editCharges = $state<number | undefined>();
	let editAugments = $state<number[]>([]);
	let editReason = $state('');
	let changeCharges = $state(false);
	let changeAugments = $state(false);

	async function loadItem() {
		if (editSlot === undefined || busy) return;
		busy = true;
		expected = null;
		error = '';
		try {
			const answer = await api.call<{ rows: InventoryRow[] }>('GET repair/items', { query: { character, slot: editSlot } });
			expected = answer.rows[0] ?? null;
			if (!expected) { error = 'Slot is empty.'; return; }
			editCharges = expected.charges === '32767' ? -1 : Number(expected.charges);
			editAugments = augmentFields.map((field) => Number(expected![field]));
			changeCharges = changeAugments = false;
		} catch (e) { error = errorText(e); }
		finally { busy = false; }
	}

	async function editItem() {
		if (!expected || busy || !validReason(editReason) || (!changeCharges && !changeAugments)) return;
		if (changeCharges && editCharges === undefined) return;
		const change = inventoryEditChange(changeCharges ? editCharges : undefined, changeAugments ? editAugments : undefined);
		if (!change) { error = 'Check charges and augment IDs.'; return; }
		if (!confirm(`Edit item #${expected.item_id} in slot ${expected.slot_id}: ${JSON.stringify(change)}? The character must stay logged out. Removed or replaced augments are destroyed.`)) return;
		busy = true;
		error = message = '';
		try {
			const answer = await api.call<{ message: string }>('POST repair/item/edit', {
				body: { character, slot: Number(expected.slot_id), expected, change, reason: editReason.trim() },
			});
			message = answer.message;
			expected = null;
			editReason = '';
		} catch (e) { error = errorText(e); }
		finally { busy = false; }
	}
</script>

{#if error}<p class="error" role="alert">{error}</p>{/if}
{#if message}<p role="status">{message}</p>{/if}
<section class="panel">
	<h3>Keyring and offline inventory repairs for character #{character}</h3>
	<p>The character must be offline. Changes are refused while world reports the character in a zone or its online
		lease is live.</p>

	<div class="panel">
		<div class="row">
			<h4>Keyring</h4>
			<button type="button" disabled={busy || loadingKeys || !validChar} onclick={() => void loadKeys(character)}>
				Refresh keys
			</button>
		</div>
		{#if manage}
			<form class="row" onsubmit={(e) => { e.preventDefault(); if (keyItemId !== undefined) void changeKey('add', keyItemId); }}>
				<label>Item ID <input type="number" min="1" bind:value={keyItemId} disabled={busy} /></label>
				<label>Keyring reason <input bind:value={keyReason} disabled={busy} /></label>
				<button disabled={busy || !keyAddReady}>Add key</button>
			</form>
		{/if}
		<ul>
			{#each keys as k (k.id)}
				<li>
					#{k.item_id} {k.name || '(unknown item)'}
					{#if manage}
						<button type="button" disabled={busy || !keyReasonOk} onclick={() => void changeKey('remove', k.item_id)}>
							Remove #{k.item_id}
						</button>
					{/if}
				</li>
			{:else}
				<li>{loadingKeys ? 'Loading…' : 'No keyring entries.'}</li>
			{/each}
		</ul>
	</div>

	{#if !manage}
		<p>Player management permission is required to modify keys or inventory items.</p>
	{:else}
		<form class="panel" onsubmit={(e) => { e.preventDefault(); void removeItem(); }}>
			<h4>Remove inventory item</h4>
			<div class="row">
				<label>Slot <input type="number" min="0" max="32767" bind:value={removeSlot} disabled={busy} /></label>
				<label>Expected item ID <input type="number" min="1" bind:value={expectedItemId} disabled={busy} /></label>
				<label>Reason <input bind:value={removeReason} disabled={busy} /></label>
				<button disabled={busy || !removeReady}>Remove item</button>
			</div>
		</form>

		<form class="panel" onsubmit={(e) => { e.preventDefault(); void addItem(); }}>
			<h4>Add inventory item</h4>
			<div class="row">
				<label>Item ID <input type="number" min="1" bind:value={addItemId} disabled={busy} /></label>
				<label>Charges <input type="number" min="-1" max="32766" bind:value={addCharges} disabled={busy} /></label>
				<label>Destination <select bind:value={addWhere}><option value="general">General inventory</option><option value="bank">Personal bank</option></select></label>
				<label>Reason <input bind:value={addReason} disabled={busy} /></label>
				<button disabled={busy || !addReady}>Add item</button>
			</div>
		</form>

		<div class="panel">
			<h4>Edit inventory item</h4>
			<label>Slot <input type="number" min="0" max="32767" bind:value={editSlot} disabled={busy} /></label>
			<button type="button" disabled={busy || editSlot === undefined} onclick={loadItem}>Read slot</button>
			{#if expected}
				<p>Item #{expected.item_id} in slot {expected.slot_id}. Removed or replaced augments are destroyed.</p>
				<form onsubmit={(e) => { e.preventDefault(); void editItem(); }}>
					<label><input type="checkbox" bind:checked={changeCharges} /> Change charges</label>
					<label>Charges <input type="number" min="-1" max="32766" bind:value={editCharges} disabled={!changeCharges || busy} /></label>
					<label><input type="checkbox" bind:checked={changeAugments} /> Change augments</label>
					{#each augmentFields as field, i (field)}
						<label>Augment {i + 1} <input type="number" min="0" bind:value={editAugments[i]} disabled={!changeAugments || busy} /></label>
					{/each}
					<label>Reason <input bind:value={editReason} disabled={busy} /></label>
					<button disabled={busy || !validReason(editReason) || (!changeCharges && !changeAugments)}>Save item</button>
				</form>
			{/if}
		</div>
	{/if}
</section>
