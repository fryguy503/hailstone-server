import { expect, it } from 'vitest';
import { logLevel } from './localLogs';
import { mergeLines, olderOffset, readLimit, visibleLogs } from './serverLogs';
import { parseHash } from './router';

it('opens the server log route and filters names without case sensitivity', () => {
	expect(parseHash('#/server-logs').name).toBe('server-logs');
	const files = [{ id: 'one', name: 'zone/World.LOG', size: 10, modified: 1 }];
	expect(visibleLogs(files, 'WORLD')).toEqual(files);
	expect(visibleLogs(files, 'crash')).toEqual([]);
});

it('overlaps older reads and merges duplicate byte offsets in order', () => {
	expect(olderOffset(readLimit)).toBe(8193);
	expect(olderOffset(100)).toBe(0);
	const first = [{ offset: 20, text: 'old' }, { offset: 30, text: 'third' }];
	expect(mergeLines(first, [{ offset: 10, text: 'first' }, { offset: 20, text: 'second' }], true))
		.toEqual([{ offset: 10, text: 'first' }, { offset: 20, text: 'second' }, { offset: 30, text: 'third' }]);
	const large = Array.from({ length: 5001 }, (_, offset) => ({ offset, text: 'line' }));
	expect(mergeLines([], large)[0].offset).toBe(1);
	expect(mergeLines([], large, true).at(-1)?.offset).toBe(4999);
});

it('colours log severity', () => {
	expect(logLevel('[World] [Error] failed')).toBe('error');
	expect(logLevel('[Warning] delayed')).toBe('warn');
	expect(logLevel('[Debug] checking')).toBe('muted');
	expect(logLevel('[Info] ready')).toBe('');
});
