// Validate JSON while preserving the spelling of numbers and strings in the formatted view.
export function formatProgressJson(text: string): string | null {
	try { JSON.parse(text); }
	catch { return null; }
	const tokens = text.match(/"(?:\\.|[^"\\])*"|[^\s{}\[\],:]+|[{}\[\],:]/g) ?? [];
	let depth = 0;
	let out = '';
	const newline = () => '\n' + '  '.repeat(depth);
	for (let i = 0; i < tokens.length; i++) {
		const token = tokens[i];
		switch (token) {
			case '{': case '[':
				out += token;
				depth++;
				if (tokens[i + 1] !== '}' && tokens[i + 1] !== ']') out += newline();
				break;
			case '}': case ']':
				depth--;
				if (tokens[i - 1] !== '{' && tokens[i - 1] !== '[') out += newline();
				out += token;
				break;
			case ',': out += token + newline(); break;
			case ':': out += ': '; break;
			default: out += token;
		}
	}
	return out;
}

export function progressExpiry(mode: 'bucket' | 'global', permanent: boolean, expiry: string): string | null {
	return permanent ? (mode === 'global' ? null : '0') : expiry;
}

// Keep the full read row unchanged, including decimal strings for unsigned 64-bit IDs.
export function inventoryEditChange(charges: number | undefined, augments: number[] | undefined) {
	if (charges !== undefined && (!Number.isInteger(charges) || charges < -1 || charges > 32766)) return null;
	if (augments !== undefined && (augments.length !== 6 || augments.some((id) =>
		!Number.isInteger(id) || id < 0 || id > 2147483647))) return null;
	if (charges === undefined && augments === undefined) return null;
	return { ...(charges === undefined ? {} : { charges }), ...(augments === undefined ? {} : { augments }) };
}
