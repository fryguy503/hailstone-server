import type { Layout } from './types';
import { spellsLayout } from './spells';
import { aaLayouts } from './aa';
import { itemsLayout } from './items';
import { placementLayouts } from './placement';

export type { Field, Layout, Section, Widget } from './types';

/** Table name to layout. */
export const layouts: Record<string, Layout> = {
	spells_new: spellsLayout,
	...aaLayouts,
	items: itemsLayout,
	...placementLayouts,
};
