import { href } from './router';
import { keyParam } from './rowform';

type Fields = Record<string, unknown>;
export interface DetailLine { label: string; text: string; link?: string }

function record(value: unknown): Fields {
	return value && typeof value === 'object' && !Array.isArray(value) ? value as Fields : {};
}

function entries(value: unknown): Fields[] {
	return Array.isArray(value) ? value.map(record) : [];
}

function text(value: unknown): string {
	return typeof value === 'string' || typeof value === 'number' || typeof value === 'boolean' ? String(value) : '';
}

export function playerEventDetails(type: string, payload: unknown): DetailLine[] {
	const p = record(payload);
	const lines: DetailLine[] = [];
	function add(label: string, value: unknown) {
		const shown = text(value);
		if (shown !== '') lines.push({ label, text: shown });
	}
	function reference(label: string, table: 'items' | 'npc_types', id: unknown, name: unknown) {
		const number = text(id);
		const title = text(name);
		if (!number && !title) return;
		const link = /^[1-9]\d*$/.test(number) ? href('/content/' + table + '/row', { key: keyParam({ id: number }) }) : undefined;
		lines.push({ label, text: [title, number && '#' + number].filter(Boolean).join(' '), link });
	}
	function item(label: string, i: Fields) {
		reference(label, 'items', i.item_id, i.item_name);
		add('Charges', i.charges);
		add('Slot', i.slot ?? i.slot_id);
		for (let n = 1; n <= 6; n++) {
			const id = i['augment_' + n + '_id'] ?? (Array.isArray(i.augment_ids) ? i.augment_ids[n - 1] : undefined);
			if (Number(id) > 0) reference('Augment', 'items', id, i['augment_' + n + '_name']);
		}
	}
	function money(label: string, data: Fields, prefix = '') {
		const coins = ['platinum', 'gold', 'silver', 'copper'];
		if (coins.some(coin => data[prefix + coin] !== undefined))
			add(label, coins.map(coin => (text(data[prefix + coin]) || '0') + ' ' + coin).join(', '));
	}
	switch (type) {
		case '14':
			item('Looted item', p);
			reference('Corpse', 'npc_types', p.npc_id, p.corpse_name);
			break;
		case '15': case '16':
			item(type === '15' ? 'Purchased item' : 'Sold item', p);
			reference('Merchant', 'npc_types', p.npc_id, p.merchant_name);
			add('Price', p.cost);
			add('Alternate currency ID', p.alternate_currency_id);
			add('Money balance', p.player_money_balance);
			add('Currency balance', p.player_currency_balance);
			break;
		case '27':
			for (const n of [1, 2]) {
				const id = p['character_' + n + '_id'] ?? p['char' + n + '_id'];
				add('Character ' + n, [text(p['character_' + n + '_name']), '#' + text(id)].filter(Boolean).join(' '));
				const items = p.entries !== undefined ? entries(p.entries).filter(i => text(i.char_id) === text(id)) : entries(p['character_' + n + '_give_items']);
				money('Money given', p.entries !== undefined ? p : record(p['character_' + n + '_give_money']), p.entries !== undefined ? 'char' + n + '_' : '');
				for (const i of items) item('Item given by character ' + n, i);
			}
			break;
		case '22':
			reference('NPC', 'npc_types', p.npc_id, p.npc_name);
			add('Quest hand-in', p.is_quest_handin);
			for (const [label, prefix, kind] of [['Handed in', 'handin', '1'], ['Returned', 'return', '2']]) {
				const items = p.entries !== undefined ? entries(p.entries).filter(i => text(i.type) === kind) : entries(p[prefix + '_items']);
				money(label + ' money', p.entries !== undefined ? p : record(p[prefix + '_money']), p.entries !== undefined ? prefix + '_' : '');
				for (const i of items) item(label + ' item', i);
			}
			break;
		case '9': case '34': case '21':
			item(type === '9' ? 'Destroyed item' : type === '34' ? 'Dropped item' : 'Picked up item', p);
			add('Reason', p.reason);
			break;
		case '44': case '45': case '46':
			reference('Killed NPC', 'npc_types', p.npc_id, p.npc_name);
			add('Combat seconds', p.combat_time_seconds);
			add('Damage per second taken', p.total_damage_per_second_taken);
			add('Healing per second taken', p.total_heal_per_second_taken);
			break;
		case '2':
			add('From zone', p.from_zone_long_name ?? p.from_zone_id);
			add('From instance', p.from_instance_id);
			add('To zone', p.to_zone_long_name ?? p.to_zone_id);
			add('To instance', p.to_instance_id);
			break;
		case '31':
			add('Killer', p.killer_name ?? p.killer_id);
			add('Damage', p.damage);
			add('Spell', p.spell_name ?? p.spell_id);
			add('Skill', p.skill_name ?? p.skill_id);
			break;
		case '12': case '13':
			add('From level', p.from_level);
			add('To level', p.to_level);
			add('Levels gained', p.levels_gained);
			add('Levels lost', p.levels_lost);
			break;
		case '3':
			add('AA points gained', p.aa_gained);
			break;
		case '4':
			add('AA ability ID', p.aa_id ?? p.aa_ability_id);
			add('Cost', p.aa_cost ?? p.cost);
			add('Previous ability', p.aa_previous_id ?? p.previous_id);
			add('Next ability', p.aa_next_id ?? p.next_id);
			break;
		case '24': case '25': case '26':
			add('Task', p.task_name);
			add('Task ID', p.task_id);
			reference('NPC', 'npc_types', p.npc_id, p.npc_name);
			add('Activity ID', p.activity_id);
			add('Completed count', p.done_count);
			break;
	}
	// Other events, and layouts written by an older server: show each plain field under its own name.
	if (!lines.length) {
		for (const [key, value] of Object.entries(p)) add(key.replace(/_/g, ' ').replace(/^./, c => c.toUpperCase()), value);
	}
	return lines;
}
