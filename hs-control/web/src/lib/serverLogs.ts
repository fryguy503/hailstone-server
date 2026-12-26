export type ServerLog = { id: string; name: string; size: number; modified: number };
export type ServerLine = { offset: number; text: string };
export type ServerLogPage = { start: number; next: number; size: number; rotated: boolean; lines: ServerLine[] };

export const readLimit = 256 * 1024;

export function olderOffset(start: number) {
	// Overlap the previous page by enough to recover a line cut at its start.
	return Math.max(0, start - readLimit + 8193);
}

export function mergeLines(previous: ServerLine[], next: ServerLine[], older = false): ServerLine[] {
	const lines = new Map(previous.map(line => [line.offset, line]));
	for (const line of next) lines.set(line.offset, line);
	const sorted = [...lines.values()].sort((a, b) => a.offset - b.offset);
	return older ? sorted.slice(0, 5000) : sorted.slice(-5000);
}

export function visibleLogs(files: ServerLog[], filter: string) {
	return files.filter(file => file.name.toLowerCase().includes(filter.toLowerCase()));
}
