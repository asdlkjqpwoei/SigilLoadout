import { useEffect, useState } from "react";
import type { ActionRow } from "@/components/actions-table/model";
import type { Lang } from "@/lib/lang";
import { call } from "../../bindings/Bridge";

type Catalog = { key: string; data: unknown };
type CatalogRequest = { promise: Promise<unknown>; data?: unknown };
const requests = new Map<string, CatalogRequest>();

const masteryRanks: Partial<Record<Lang, string[]>> = {
	en: ["Style Rank 1", "Style Rank 2", "Style Rank 3", "Style Rank EX"],
	ja: ["\u30b9\u30bf\u30a4\u30eb\u30e9\u30f3\u30af1", "\u30b9\u30bf\u30a4\u30eb\u30e9\u30f3\u30af2", "\u30b9\u30bf\u30a4\u30eb\u30e9\u30f3\u30af3", "\u30b9\u30bf\u30a4\u30eb\u30e9\u30f3\u30afEX"],
	ko: ["\uc2a4\ud0c0\uc77c \ub7ad\ud06c 1", "\uc2a4\ud0c0\uc77c \ub7ad\ud06c 2", "\uc2a4\ud0c0\uc77c \ub7ad\ud06c 3", "\uc2a4\ud0c0\uc77c \ub7ad\ud06c EX"],
};

const masteryTitles: Partial<Record<Lang, string>> = {
	ja: "\u30de\u30b9\u30bf\u30fc\u30b9\u30ad\u30eb",
	ko: "\ub9c8\uc2a4\ud130 \uc2a4\ud0ac",
};

export function actionDisplayRow(row: ActionRow, lang: Lang, names: Record<string, string> | null): ActionRow {
	const key = row.originals.actionName_;
	if (!key || lang === "zh") {
		return row;
	}

	const fallback = lang === "en" ? "Action " + row.id : row.id;
	const label = names?.[key] ?? (lang === "ja" || /^[\x20-\x7e]+$/.test(key) ? key : fallback);
	return { ...row, originals: { ...row.originals, abilityTag_: label } };
}

export function masteryRankLabel(key: string, label: string, lang: Lang): string {
	const index = Number(key.split("-", 1)[0]);
	return masteryRanks[lang]?.[index] ?? label;
}

export function masteryTitle(lang: Lang, title: string): string {
	return masteryTitles[lang] ?? title;
}

export function loadCatalog<T>(method: string, lang?: Lang): Promise<T> {
	const key = catalogKey(method, lang);
	const cached = requests.get(key);
	if (cached) {
		return cached.promise as Promise<T>;
	}

	const request = {promise: call(method, lang ? [lang] : [])} as CatalogRequest;
	requests.set(key, request);
	void request.promise.then(store, forget);
	return request.promise as Promise<T>;

	function store(data: unknown) {
		request.data = data;
	}

	function forget() {
		requests.delete(key);
	}
}

export function useLocaleCatalog<T>(method: string | null, lang: Lang): T | null {
	const key = method ? catalogKey(method, lang) : "";
	const [catalog, setCatalog] = useState<Catalog | null>(null);
	const data = requests.get(key)?.data;
	useEffect(load, [data, key, lang, method]);
	return (data ?? (catalog?.key === key ? catalog.data : null)) as T | null;

	function load() {
		if (!method || data !== undefined) {
			return;
		}

		let active = true;
		void loadCatalog<T>(method, lang).then(receive, ignore);
		return cancel;

		function cancel() {
			active = false;
		}

		function ignore() {
		}

		function receive(data: unknown) {
			if (active) {
				setCatalog({key, data});
			}
		}
	}
}

function catalogKey(method: string, lang?: Lang): string {
	return method + "/" + (lang ?? "");
}
