import { expect, it } from 'vitest';
import { playerEventDetails } from './playerEventDetails';

it.each([
	['14', { item_id: 3, item_name: '<script>', npc_id: 9, corpse_name: 'Rat' }, 'Looted item', '<script> #3'],
	['15', { item_id: 3, cost: 50 }, 'Price', '50'],
	['16', { item_id: 3, cost: 40 }, 'Price', '40'],
	['9', { item_id: 3 }, 'Destroyed item', '#3'],
	['34', { item_id: 3 }, 'Dropped item', '#3'],
	['21', { item_id: 3 }, 'Picked up item', '#3'],
	['44', { npc_id: 9 }, 'Killed NPC', '#9'],
	['45', { npc_id: 9 }, 'Killed NPC', '#9'],
	['46', { npc_id: 9 }, 'Killed NPC', '#9'],
	['2', { from_zone_long_name: 'Qeynos', to_zone_long_name: 'Freeport' }, 'To zone', 'Freeport'],
	['31', { killer_name: 'Rat', damage: 25 }, 'Damage', '25'],
	['12', { from_level: 1, to_level: 2 }, 'To level', '2'],
	['13', { from_level: 2, to_level: 1 }, 'To level', '1'],
	['3', { aa_gained: 2 }, 'AA points gained', '2'],
	['4', { aa_id: 3, aa_cost: 5 }, 'Cost', '5'],
	['4', { aa_ability_id: '3', cost: '5' }, 'Cost', '5'],
	['24', { task_id: 5, task_name: 'Quest', npc_id: 9 }, 'Task', 'Quest'],
	['25', { task_id: 5, done_count: 2 }, 'Completed count', '2'],
	['26', { task_id: 5, activity_id: 1 }, 'Activity ID', '1'],
] as const)('maps event %s', (type, payload, label, text) => {
	expect(playerEventDetails(type, payload)).toContainEqual(expect.objectContaining({ label, text }));
});

it('links content and preserves escaped text for the renderer', () => {
	const lines = playerEventDetails('14', { item_id: 2, item_name: '<img>', npc_id: 8 });
	expect(lines[0]).toMatchObject({ link: expect.stringContaining('/content/items/row'), text: '<img> #2' });
	expect(lines[1].link).toContain('/content/npc_types/row');
});

it('maps both sides of JSON and ETL trades', () => {
	const json = playerEventDetails('27', { character_1_id: 1, character_2_id: 2,
		character_1_give_items: [{ item_id: 3 }], character_2_give_items: [{ item_id: 4 }] });
	const etl = playerEventDetails('27', { char1_id: '1', char2_id: '2',
		entries: [{ char_id: '1', item_id: '3' }, { char_id: '2', item_id: '4' }] });
	expect(etl).toEqual(json);
	expect(json).toContainEqual(expect.objectContaining({ label: 'Item given by character 2', text: '#4' }));
});

it('maps handed-in and returned items for JSON and ETL', () => {
	const json = playerEventDetails('22', { npc_id: 1, handin_items: [{ item_id: 3 }], return_items: [{ item_id: 4 }] });
	const etl = playerEventDetails('22', { npc_id: '1', entries: [{ type: '1', item_id: '3' }, { type: '2', item_id: '4' }] });
	expect(etl).toEqual(json);
	expect(json).toContainEqual(expect.objectContaining({ label: 'Returned item', text: '#4' }));
});

it('shows the plain fields of an event without its own layout', () => {
	expect(playerEventDetails('43', { message: 'late packets', nested: { a: 1 } })).toEqual([{ label: 'Message', text: 'late packets' }]);
	expect(playerEventDetails('47', { to_slot: 33 })).toEqual([{ label: 'To slot', text: '33' }]);
});
