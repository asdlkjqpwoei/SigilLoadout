import type { ColumnSizingState } from "@tanstack/react-table";

type BodyWidth = {
	chrome: number;
	widest: HTMLElement | null;
	width: number;
};

type ColumnWidth = {
	id: string;
	body?: BodyWidth;
	value?: HTMLElement;
	headings: HTMLElement[];
	padding: number;
	natural: number;
};

export function measureActionColumns(
	table: HTMLTableElement,
	headers: HTMLElement[],
	fixed: Record<string, number>,
	scale: number,
): ColumnSizingState {
	const body = readBodyWidths(table, fixed, scale);
	const ruler = document.createElement("div");
	ruler.style.cssText = "position:fixed;left:-99999px;top:0;display:flex;flex-direction:column;" +
		"align-items:flex-start;width:max-content;white-space:nowrap;visibility:hidden;pointer-events:none";
	const columns: ColumnWidth[] = [];
	const sizes: ColumnSizingState = {};
	for (const heading of headers) {
		const id = heading.dataset.colId;
		if (!id) {
			continue;
		}

		if (fixed[id]) {
			sizes[id] = fixed[id];
			continue;
		}

		const natural = heading.getBoundingClientRect().width / scale;
		const inner = heading.firstElementChild as HTMLElement | null;
		const content = body.get(id);
		const sample = content?.widest ? addSample(ruler, content.widest) : undefined;
		const labels: HTMLElement[] = [];
		for (const line of heading.querySelectorAll<HTMLElement>("[data-head-line]")) {
			labels.push(addSample(ruler, line));
		}

		columns.push({
			id, body: content, value: sample, headings: labels, natural,
			padding: inner ? Math.max(0, natural - inner.clientWidth) : 0,
		});
	}

	// Attach all samples together so text fitting requires just one layout.
	document.body.appendChild(ruler);
	for (const column of columns) {
		const valueWidth = column.value?.getBoundingClientRect().width ?? 0;
		let width = Math.max(column.natural, (column.body?.width ?? 0) + (column.body?.chrome ?? 0));
		if (valueWidth > 0) {
			width = Math.max(width, valueWidth + (column.body?.chrome ?? 0) + 2);
		}

		for (const sample of column.headings) {
			width = Math.max(width, sample.getBoundingClientRect().width + column.padding);
		}

		sizes[column.id] = Math.max(1, Math.ceil(width) + 1);
	}

	ruler.remove();
	return sizes;
}

function addSample(ruler: HTMLElement, element: HTMLElement): HTMLElement {
	const style = getComputedStyle(element);
	const sample = document.createElement("span");
	sample.style.fontFamily = style.fontFamily;
	sample.style.fontSize = style.fontSize;
	sample.style.fontStyle = style.fontStyle;
	sample.style.fontWeight = style.fontWeight;
	sample.style.fontVariantNumeric = style.fontVariantNumeric;
	sample.style.fontFeatureSettings = style.fontFeatureSettings;
	sample.style.letterSpacing = style.letterSpacing;
	sample.textContent = element.textContent;
	ruler.appendChild(sample);
	return sample;
}

function readBodyWidths(table: HTMLTableElement, fixed: Record<string, number>, scale: number): Map<string, BodyWidth> {
	const body = new Map<string, BodyWidth>();
	for (const td of table.querySelectorAll<HTMLElement>("tbody td[data-col-id]")) {
		const id = td.dataset.colId;
		const cell = td.firstElementChild as HTMLElement | null;
		if (!id || fixed[id] || !cell) {
			continue;
		}

		let column = body.get(id);
		if (!column) {
			column = {chrome: Math.max(0, td.getBoundingClientRect().width / scale - cell.clientWidth), widest: null, width: 0};
			body.set(id, column);
		}

		if (cell.matches(".truncate")) {
			readLayer(cell, column);
		}
		for (const layer of cell.querySelectorAll<HTMLElement>(".truncate")) {
			readLayer(layer, column);
		}
	}

	return body;
}

function readLayer(layer: HTMLElement, column: BodyWidth) {
	const width = layer.scrollWidth;
	if (!column.widest || width > column.width) {
		column.widest = layer;
		column.width = width;
	}
}
