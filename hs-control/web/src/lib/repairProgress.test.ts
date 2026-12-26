import { expect, it } from 'vitest';
import { formatProgressJson, inventoryEditChange, progressExpiry } from './repairProgress';

it('formats nested JSON without changing numeric IDs or escaped strings', () => {
	const text = '{"id":9007199254740993,"nested":{"key":"a,b:\\"c"},"empty":[]}';
	const formatted = formatProgressJson(text);
	expect(formatted).toContain('9007199254740993');
	expect(formatted).toContain('\n  "nested": {');
	expect(formatted).toContain('"a,b:\\"c"');
	expect(JSON.parse(formatted!)).toEqual(JSON.parse(text));
});

it('detects invalid JSON for the warning and preserves valid scalar values', () => {
	expect(formatProgressJson('{bad')).toBeNull();
	expect(formatProgressJson('0')).toBe('0');
	expect(formatProgressJson('null')).toBe('null');
	expect(formatProgressJson('{"x":{}}')).toBe('{\n  "x": {}\n}');
});

it('distinguishes the permanent and zero expiration of quest globals', () => {
	expect(progressExpiry('global', true, '0')).toBeNull();
	expect(progressExpiry('global', false, '0')).toBe('0');
	expect(progressExpiry('bucket', true, '123')).toBe('0');
	expect(progressExpiry('bucket', false, '123')).toBe('123');
});

it('only sends explicitly changed inventory fields and validates charge/augment boundaries', () => {
	expect(inventoryEditChange(-1, undefined)).toEqual({ charges: -1 });
	expect(inventoryEditChange(32767, undefined)).toBeNull();
	expect(inventoryEditChange(undefined, [1, 0, 0, 0, 0, 0])).toEqual({ augments: [1, 0, 0, 0, 0, 0] });
	expect(inventoryEditChange(undefined, [1])).toBeNull();
	expect(inventoryEditChange(undefined, [0, 0, 0, 0, 0, -1])).toBeNull();
	expect(inventoryEditChange(undefined, undefined)).toBeNull();
});
