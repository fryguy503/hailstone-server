import { expect, it } from 'vitest';
import { etlDestination, filterEventSettings, retentionChoices, emptyFilters, eventChange, eventQuery, eventTime, shorterRetention, validRetention } from './playerEvents';
import { parseHash } from './router';
import { eventRefreshPause, refreshIntervals, eventSettingsChanged, validEventWebhook, eventWebhookConfirmation } from './playerEvents';

const original = { id: '9', event_name: 'Loot item', event_enabled: '1', retention_days: '60', etl_enabled: '1', discord_webhook_id: '0' };

it('offers beta refresh periods and pauses after errors, on later pages and for any unapplied filter', () => {
	expect(refreshIntervals).toEqual([1000, 5000, 10000, 60000]);
	const applied = { ...emptyFilters, event_type_id: '9' };
	expect(eventRefreshPause({ ...applied }, applied, 0, '')).toBe('');
	expect(eventRefreshPause(applied, applied, 50, '')).toContain('first page');
	expect(eventRefreshPause(applied, applied, 0, 'Offline')).toContain('successful search');
	for (const key of Object.keys(emptyFilters))
		expect(eventRefreshPause({ ...applied, [key]: '0' }, applied, 0, '')).toContain('filters');
});

it('filters player events by UTC bounds and keeps zero-valued IDs', () => {
	expect(eventTime('1791203400')).toBe('2026-10-05 12:30:00');
	expect(eventTime('')).toBe('Unknown');
	expect(parseHash('#/player-events').name).toBe('player-events');
	const filters = { ...emptyFilters, q: ' Loot ', zone_id: '0', from: '2026-10-05T12:30', to: '2026-10-05T12:40' };
	expect(eventQuery({ ...filters, character_name: ' Fixture ' }, 50).character_name).toBe('Fixture');
	expect(() => eventQuery({ ...filters, character_name: 'é'.repeat(33) }, 0)).toThrow('64');
	expect(eventQuery(filters, 50)).toMatchObject({ q: 'Loot', zone_id: '0', offset: 50, from: 1791203400, to: 1791204000 });
	expect(() => eventQuery({ ...filters, to: '2026-10-04T12:30' }, 0)).toThrow('precedes');
	expect(() => eventQuery({ ...filters, character_id: '-1' }, 0)).toThrow('Character ID');
	expect(() => eventQuery({ ...filters, q: 'é'.repeat(51) }, 0)).toThrow('100');
});

it('warns when reducing retention from finite or unlimited and accepts 0–3650 days', () => {
	expect(shorterRetention(original, 0)).toBe(false);
	expect(shorterRetention(original, 60)).toBe(false);
	expect(shorterRetention(original, 59)).toBe(true);
	expect(shorterRetention({ ...original, retention_days: '0' }, 3650)).toBe(true);
	expect([0, 3650, 3651, -1, 1.5, undefined].map(validRetention)).toEqual([true, true, false, false, false, false]);
});

it('sends only setting fields and preserves ETL and before values', () => {
	const input = { ...original, unrelated: 'ignored' };
	expect(eventChange(input, false, 0, ' edit ')).toEqual({
		before: original, row: { ...original, event_enabled: '0', retention_days: '0' }, reason: 'edit',
	});
	expect(input.event_enabled).toBe('1');
});

it('toggles supported detail routing without changing collection or adding route metadata to the write', () => {
	const routes = { '9': 'player_event_loot_items' };
	expect(etlDestination(routes, original.id)).toBe(routes['9']);
	const disabled = eventChange(original, true, 60, ' Pause routing ', routes, false);
	expect(disabled).toEqual({ before: original, row: { ...original, etl_enabled: '0' }, reason: 'Pause routing' });
	const off = { ...disabled.row, event_enabled: '0' };
	expect(eventChange(off, false, 60, 'Restore routing', routes, true)).toEqual({
		before: off, row: { ...off, etl_enabled: '1' }, reason: 'Restore routing',
	});
});

it('keeps ETL unchanged without a supported route while allowing other settings to change', () => {
	for (const routes of [undefined, { '8': 'another_table' }, { '9': '' }, { '9': 'invalid table' }, Object.create({ '9': 'inherited' })]) {
		expect(etlDestination(routes, '9')).toBe('');
		expect(eventChange(original, false, 30, 'Adjust retention', routes, false).row)
			.toEqual({ ...original, event_enabled: '0', retention_days: '30' });
	}
});

it('filters event settings locally by exact ID or partial name and offers standard retention periods', () => {
	const rows = [original, { ...original, id: '19', event_name: 'Went online' }];
	expect(filterEventSettings(rows, ' 9 ')).toEqual([original]);
	expect(filterEventSettings(rows, ' LooT ')).toEqual([original]);
	expect(filterEventSettings(rows, '')).toEqual(rows);
	expect(filterEventSettings(rows, 'no matches')).toEqual([]);
	expect(retentionChoices).toEqual([0, 7, 14, 30, 90, 180, 365]);
});

it('preserves the current webhook in drafts and detects route-only changes', () => {
	const active = { id: '8', name: 'Operations', fingerprint: '', configured: true,
		deleted: false, missing: false, inRange: true, categories: [], events: [] };
	const webhooks = [active, { ...active, id: '9', deleted: true }, { ...active, id: '10', configured: false }];
	expect(eventSettingsChanged(original, true, 60, false, '0')).toBe(false);
	expect(eventSettingsChanged(original, true, 60, false, '8')).toBe(true);
	expect(eventSettingsChanged({ ...original, discord_webhook_id: '8' }, true, 60, false, '0')).toBe(true);
	expect(validEventWebhook(original, '8', webhooks)).toBe(true);
	for (const id of ['08', '9', '10', '300', '77'])
		expect(validEventWebhook(original, id, webhooks)).toBe(false);
	const set = eventChange(original, true, 60, 'route', undefined, undefined, '8');
	expect(set).toEqual({ before: original, row: { ...original, discord_webhook_id: '8' }, reason: 'route' });
	expect(eventWebhookConfirmation(original, '8', webhooks)).toContain('Operations');
	expect(eventWebhookConfirmation(original, '8', webhooks)).toContain('private speech and trades');
	const broken = { ...original, discord_webhook_id: '9' };
	expect(validEventWebhook(broken, '9', [])).toBe(true);
	expect(eventChange(broken, false, 60, 'pause').row.discord_webhook_id).toBe('9');
	expect(eventWebhookConfirmation(broken, '9', [])).toBe('');
	expect(validEventWebhook(broken, '0', [])).toBe(true);
	expect(eventChange(broken, true, 60, 'clear', undefined, undefined, '0').row.discord_webhook_id).toBe('0');
	expect(eventWebhookConfirmation(broken, '0', [])).toContain('Remove');
	expect(eventWebhookConfirmation(broken, '8', webhooks)).toContain('private speech and trades');
});
