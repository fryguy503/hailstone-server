import { validReason } from './definitions';

export interface ZoneAccess {
	id: number;
	short_name: string;
	long_name: string;
	flag_needed: string;
	required: boolean;
	granted: boolean;
}

export function filterZones(zones: ZoneAccess[], query: string, grantedOnly: boolean): ZoneAccess[] {
	const text = query.trim().toLowerCase();
	return zones.filter(zone => (!grantedOnly || zone.granted) &&
		[zone.short_name, zone.long_name, String(zone.id)].some(value => value.toLowerCase().includes(text)));
}

export function canChangeZoneFlags(zones: number[], reason: string): boolean {
	return zones.length > 0 && zones.length <= 100 && zones.every(id => Number.isInteger(id) && id > 0 && id <= 2147483647)
		&& validReason(reason);
}

export const guildPageSize = 100;

export function positiveId(value: string | undefined): number {
	return value && /^[1-9][0-9]*$/.test(value) && Number(value) <= 4294967295 ? Number(value) : 0;
}

export function rankHasPermission(mask: number, rank: number): boolean {
	return rank >= 1 && rank <= 8 && !!(mask & (1 << (8 - rank)));
}
