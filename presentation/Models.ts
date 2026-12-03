export type ActionField = { key: string; original: string; value: string | null; kind?: string };
export type BuffInfo = Record<string, any>;
export type HiddenMotion = Record<string, any>;
export type MotInfo = Record<string, any>;
export type ParamLabels = Record<string, any>;
export type StatusCatalog = Record<string, any>;
export type TrackChild = Record<string, any>;
export type TrackInfo = { sub: string; kind: string; file?: string; rows?: number };

export class TrackRow {
	[key: string]: any;

	constructor(fields: Partial<TrackRow> = {}) {
		Object.assign(this, fields);
	}
}

export class TrackTable {
	sub = "";
	kind = "";
	columns: string[] = [];
	rows: TrackRow[] = [];

	constructor(fields: Partial<TrackTable> = {}) {
		Object.assign(this, fields);
	}
}
