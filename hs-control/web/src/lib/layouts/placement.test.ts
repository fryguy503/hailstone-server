import { expect, it } from 'vitest';
import doorsHeader from '@server/common/repositories/base/base_doors_repository.h?raw';
import trapsHeader from '@server/common/repositories/base/base_traps_repository.h?raw';
import zone_pointsHeader from '@server/common/repositories/base/base_zone_points_repository.h?raw';
import ground_spawnsHeader from '@server/common/repositories/base/base_ground_spawns_repository.h?raw';
import objectRepositoryHeader from '@server/common/repositories/base/base_object_repository.h?raw';
import petsHeader from '@server/common/repositories/base/base_pets_repository.h?raw';
import pets_equipmentsetHeader from '@server/common/repositories/base/base_pets_equipmentset_repository.h?raw';
import pets_equipmentset_entriesHeader from '@server/common/repositories/base/base_pets_equipmentset_entries_repository.h?raw';
import spawn_conditionsHeader from '@server/common/repositories/base/base_spawn_conditions_repository.h?raw';
import spawn_eventsHeader from '@server/common/repositories/base/base_spawn_events_repository.h?raw';
import npc_scale_global_baseHeader from '@server/common/repositories/base/base_npc_scale_global_base_repository.h?raw';
import dynamic_zone_templatesHeader from '@server/common/repositories/base/base_dynamic_zone_templates_repository.h?raw';
import trapHeader from '@server/zone/trap.h?raw';
import spawnHeader from '@server/zone/spawn2.h?raw';
import objectHeader from '@server/zone/object.h?raw';
import { layouts } from './index';
import { placementLayouts } from './placement';
import { groupColumns } from '../rowform';
import type { TableDesc } from '../api-types';

it('registers every placement-related layout, with no repeated columns', () => {
	expect(Object.keys(placementLayouts)).toHaveLength(12);
	for (const [name, layout] of Object.entries(placementLayouts)) {
		expect(layouts[name]).toBe(layout);
		const columns = layout.sections.flatMap(section => section.columns);
		expect(new Set(columns).size).toBe(columns.length);
		const table = { name, key: ['id'], columns: [{ name: 'id', hashed: true, writable: true }, { name: 'extra', hashed: true, writable: true }] } as TableDesc;
		expect(groupColumns(table).flatMap(group => group.columns.map(c => c.name))).toEqual(['id', 'extra']);
	}
});

it('keeps enum values aligned with server declarations', () => {
	for (const [table, field, header, enumNames] of [
		['traps', 'effect', trapHeader, ['trapTypeDebuff', 'trapTypeAlarm', 'trapTypeMysticSpawn', 'trapTypeBanditSpawn', 'trapTypeDamage']],
		['spawn_events', 'action', spawnHeader, ['ActionSet', 'ActionAdd', 'ActionSubtract', 'ActionMultiply', 'ActionDivide']],
		['object', 'type', objectHeader, ['StaticLocked', 'Temporary']],
	] as const) {
		const widget = placementLayouts[table].fields[field].widget;
		expect(widget?.kind).toBe('select');
		if (widget?.kind !== 'select') throw new Error('Expected enum select.');
		for (const [value, name] of enumNames.entries()) {
			expect(header).toMatch(new RegExp(name + '\\s*=\\s*' + value + '\\b'));
			expect(widget.options[String(value)]).toBeTruthy();
		}
	}
});

const headers: Record<string, string> = {
	doors: doorsHeader,
	traps: trapsHeader,
	zone_points: zone_pointsHeader,
	ground_spawns: ground_spawnsHeader,
	object: objectRepositoryHeader,
	pets: petsHeader,
	pets_equipmentset: pets_equipmentsetHeader,
	pets_equipmentset_entries: pets_equipmentset_entriesHeader,
	spawn_conditions: spawn_conditionsHeader,
	spawn_events: spawn_eventsHeader,
	npc_scale_global_base: npc_scale_global_baseHeader,
	dynamic_zone_templates: dynamic_zone_templatesHeader,
};

it('uses only columns in the server repository definitions', () => {
	for (const [table, layout] of Object.entries(placementLayouts)) {
		const header = headers[table];
		const start = header.indexOf('static std::vector<std::string> Columns()');
		expect(start).toBeGreaterThan(-1);
		const columns = new Set([...header.slice(start, header.indexOf('};', start)).matchAll(/"`?([A-Za-z0-9_]+)`?"/g)].map(m => m[1]));
		for (const section of layout.sections) for (const column of section.columns) expect(columns.has(column), table + "." + column).toBe(true);
		for (const column of Object.keys(layout.fields)) expect(columns.has(column), table + "." + column).toBe(true);
	}
});
