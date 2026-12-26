import { utf8Bytes } from './columns';
import { validDestination, webhookLabel } from './logSettings';
import type { EventSetting, WebhookRow } from './api-types';

export const retentionChoices = [0, 7, 14, 30, 90, 180, 365];

export function filterEventSettings(rows: EventSetting[], text: string) {
	const term = text.trim().toLowerCase();
	return rows.filter(row => row.id === term || row.event_name.toLowerCase().includes(term));
}

export const eventIds = { character_id: 'Character ID', event_type_id: 'Event type ID', zone_id: 'Zone ID' };
export const emptyFilters = { q: '', character_name: '', character_id: '', event_type_id: '', zone_id: '', from: '', to: '' };
export const refreshIntervals = [1000, 5000, 10000, 60000];

export function eventRefreshPause(filters: typeof emptyFilters, applied: typeof emptyFilters, offset: number, error: string) {
	if (error) return 'Run a successful search to resume.';
	if (offset) return 'Return to the first page to resume.';
	if ((Object.keys(emptyFilters) as (keyof typeof emptyFilters)[]).some(key => filters[key] !== applied[key]))
		return 'Apply or reset the filters to resume.';
	return '';
}

function seconds(text: string) {
	if (!text) return undefined;
	const ms = Date.parse(text + 'Z');
	if (!Number.isFinite(ms) || !new Date(ms).toISOString().startsWith(text) || ms < 0 || ms / 1000 > 4294967295)
		throw new Error('Choose a valid UTC date from 1970 onwards.');
	return ms / 1000;
}

export function eventTime(raw: string) {
	const date = new Date(Number(raw) * 1000);
	return raw && Number.isFinite(date.getTime()) ? date.toISOString().slice(0, 19).replace('T', ' ') : 'Unknown';
}

export function eventQuery(filters: typeof emptyFilters, offset: number) {
	if (utf8Bytes(filters.q.trim()) > 100) throw new Error('The event name filter exceeds 100 UTF-8 bytes.');
	for (const key of Object.keys(eventIds) as (keyof typeof eventIds)[]) {
		if (filters[key] && (!/^\d+$/.test(filters[key]) || Number(filters[key]) > 4294967295))
			throw new Error(eventIds[key] + ' must be a nonnegative 32-bit integer.');
	}
	if (utf8Bytes(filters.character_name.trim()) > 64) throw new Error('Character name exceeds 64 UTF-8 bytes.');
	const from = seconds(filters.from);
	const to = seconds(filters.to);
	if (from !== undefined && to !== undefined && to < from) throw new Error('End time precedes start time.');
	return { ...filters, q: filters.q.trim(), character_name: filters.character_name.trim(), action: 'events', from, to, offset };
}

export function validRetention(days: number | undefined): days is number {
	return days !== undefined && Number.isInteger(days) && days >= 0 && days <= 3650;
}

export function shorterRetention(before: EventSetting, days: number | undefined) {
	const previous = Number(before.retention_days);
	return validRetention(days) && days > 0 && (previous === 0 || days < previous);
}

export type EtlRoutes = Record<string, string>;

export function etlDestination(routes: EtlRoutes | undefined, id: string) {
	if (!routes || !Object.hasOwn(routes, id)) return '';
	const table = routes[id];
	return typeof table === 'string' && /^[A-Za-z_][A-Za-z0-9_]*$/.test(table) ? table : '';
}

export function eventChange(before: EventSetting, enabled: boolean, days: number, reason: string, routes?: EtlRoutes, etl?: boolean, webhookId = before.discord_webhook_id) {
	const { id, event_name, event_enabled, retention_days, etl_enabled, discord_webhook_id } = before;
	const original = { id, event_name, event_enabled, retention_days, etl_enabled, discord_webhook_id };
	const row = { ...original, event_enabled: enabled ? '1' : '0', retention_days: String(days), discord_webhook_id: webhookId };
	if (etl !== undefined && etlDestination(routes, id)) row.etl_enabled = etl ? '1' : '0';
	return {
		before: original,
		row,
		reason: reason.trim(),
	};
}

export function validEventWebhook(before: EventSetting, id: string, webhooks: WebhookRow[]) {
	return id === before.discord_webhook_id || validDestination(id, webhooks);
}

export function eventSettingsChanged(before: EventSetting, enabled: boolean, days: number | undefined,
	etlChanged: boolean, webhookId: string) {
	return etlChanged || enabled !== (before.event_enabled === '1') ||
		days !== Number(before.retention_days) || webhookId !== before.discord_webhook_id;
}

export const discordWarning = 'Event details, including private speech and trades, may be sent to Discord.';

export function eventWebhookConfirmation(before: EventSetting, id: string, webhooks: WebhookRow[]) {
	if (id === before.discord_webhook_id) return '';
	if (id === '0') return ' Remove the Discord route.';
	return ' Route to ' + webhookLabel(id, webhooks) + '. ' + discordWarning;
}
