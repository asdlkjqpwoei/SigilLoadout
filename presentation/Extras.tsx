import { memo, useEffect, useRef, useState, type ReactNode } from "react";
import { Accordion, AccordionContent, AccordionItem, AccordionTrigger } from "@/components/ui/accordion";
import { Button } from "@/components/ui/button";
import { Checkbox } from "@/components/ui/checkbox";
import type { Lang } from "@/lib/lang";
import { loadCatalog, masteryRankLabel, useLocaleCatalog } from "@/lib/Locale";
import { ImportTable, LoadExtraMasteries, LoadNativeMasteries, SaveExtraMasteries } from "../../bindings/sigilloadout/service/extras";
import { LoadSkillboardEdits } from "../../bindings/sigilloadout/service/skillboardservice";

type MasteryParams = { key: string; values: number[] };
type MasteryRow = MasteryParams & { hash: string; diamonds?: number; more?: MasteryParams[] };
type MasteryTier = { key: string; label: string; rows: MasteryRow[] };
type MasteryType = { hash: string; rows: MasteryRow[]; skills: MasteryTier[] };
type MasteryRule = { group: string; skills: number };
type MasteryEdit = { key: string; values: (number | null)[] };
type MasteryCharacter = { id: string; types: MasteryType[] };
type MasteryText = Record<string, { name: string; rows: string[] }>;
type Selection = Record<string, string[]>;
type CharacterCatalog = Record<string, { hash: string; color: string }>;
export type ImportEditor = "actions" | "limitBonus" | "sigilEditor" | "skillboard";
const emptyMasteryText: MasteryText = {};

const labels = {
	zh: {
		extra: "\u989d\u5916\u4e13\u7cbe", importTitle: "\u5bfc\u5165\u5df2\u4fee\u6539\u6570\u636e\u8868",
		importButton: "\u9009\u62e9\u6570\u636e\u8868", loading: "\u6b63\u5728\u5bfc\u5165...",
		apply: "\u6e38\u620f\u91cd\u7b97\u89d2\u8272\u72b6\u6001\u65f6\u751f\u6548\u3002\u9636\u6bb5\u6761\u4ef6\u4f1a\u5408\u8ba1\u6e38\u620f\u5185\u548c\u989d\u5916\u6fc0\u6d3b\u7684\u6280\u80fd\u3002",
		nativeActive: "\u6e38\u620f\u5185\u5df2\u6fc0\u6d3b", phaseActive: "\u5df2\u6fc0\u6d3b",
		nativeUnavailable: "\u8f7d\u5165\u6e38\u620f\u5b58\u6863\u540e\u53ef\u67e5\u770b\u5df2\u6fc0\u6d3b\u7684\u4e13\u7cbe\u3002",
		success: "\u5bfc\u5165\u503c\u5df2\u5199\u5165\u3002",
		ignored: "\u6ca1\u6709\u53ef\u5bfc\u5165\u7684\u53ef\u7f16\u8f91\u503c\u3002",
	},
	en: {
		extra: "Extra Masteries", importTitle: "Import modified tables",
		importButton: "Choose data table", loading: "Importing...",
		apply: "Selections apply when the game rebuilds the character state. Phase requirements count both in-game and extra skills.",
		nativeActive: "Active in game", phaseActive: "Active skills",
		nativeUnavailable: "Load a game save to see its active masteries.",
		success: "Imported values saved.",
		ignored: "No editable changes to import.",
	},
	ja: {
		extra: "\u8ffd\u52a0\u30de\u30b9\u30bf\u30fc\u30b9\u30ad\u30eb", importTitle: "\u5909\u66f4\u6e08\u307f\u30c6\u30fc\u30d6\u30eb\u306e\u30a4\u30f3\u30dd\u30fc\u30c8",
		importButton: "\u30c7\u30fc\u30bf\u30c6\u30fc\u30d6\u30eb\u3092\u9078\u629e", loading: "\u30a4\u30f3\u30dd\u30fc\u30c8\u4e2d...",
		apply: "\u30ad\u30e3\u30e9\u30af\u30bf\u30fc\u306e\u72b6\u614b\u66f4\u65b0\u6642\u306b\u53cd\u6620\u3055\u308c\u307e\u3059\u3002\u6bb5\u968e\u306b\u306f\u30b2\u30fc\u30e0\u5185\u3068\u8ffd\u52a0\u306e\u30b9\u30ad\u30eb\u304c\u7b97\u5165\u3055\u308c\u307e\u3059\u3002",
		nativeActive: "\u30b2\u30fc\u30e0\u5185\u3067\u6709\u52b9", phaseActive: "\u6709\u52b9\u30b9\u30ad\u30eb",
		nativeUnavailable: "\u30bb\u30fc\u30d6\u30c7\u30fc\u30bf\u3092\u30ed\u30fc\u30c9\u3059\u308b\u3068\u6709\u52b9\u306a\u30de\u30b9\u30bf\u30ea\u30fc\u304c\u8868\u793a\u3055\u308c\u307e\u3059\u3002",
		success: "\u30a4\u30f3\u30dd\u30fc\u30c8\u3057\u305f\u5024\u3092\u4fdd\u5b58\u3057\u307e\u3057\u305f\u3002",
		ignored: "\u30a4\u30f3\u30dd\u30fc\u30c8\u3067\u304d\u308b\u7de8\u96c6\u5024\u304c\u3042\u308a\u307e\u305b\u3093\u3002",
	},
	ko: {
		extra: "\ucd94\uac00 \ub9c8\uc2a4\ud130 \uc2a4\ud0ac", importTitle: "\uc218\uc815\ud55c \ud14c\uc774\ube14 \uac00\uc838\uc624\uae30",
		importButton: "\ub370\uc774\ud130 \ud14c\uc774\ube14 \uc120\ud0dd", loading: "\uac00\uc838\uc624\ub294 \uc911...",
		apply: "\uce90\ub9ad\ud130 \uc0c1\ud0dc\uac00 \uac31\uc2e0\ub420 \ub54c \uc801\uc6a9\ub429\ub2c8\ub2e4. \ub2e8\uacc4 \uc870\uac74\uc740 \uac8c\uc784 \ub0b4 \ubc0f \ucd94\uac00 \uc2a4\ud0ac\uc744 \ud569\uc0b0\ud569\ub2c8\ub2e4.",
		nativeActive: "\uac8c\uc784\uc5d0\uc11c \ud65c\uc131\ud654\ub428", phaseActive: "\ud65c\uc131\ud654\ub41c \uc2a4\ud0ac",
		nativeUnavailable: "\uc800\uc7a5 \ub370\uc774\ud130\ub97c \ubd88\ub7ec\uc624\uba74 \ud65c\uc131 \ud2b9\ud654\ub97c \ubcfc \uc218 \uc788\uc2b5\ub2c8\ub2e4.",
		success: "\uac00\uc838\uc628 \uac12\uc744 \uc800\uc7a5\ud588\uc2b5\ub2c8\ub2e4.",
		ignored: "\uac00\uc838\uc62c \uc218 \uc788\ub294 \ud3b8\uc9d1 \uac12\uc774 \uc5c6\uc2b5\ub2c8\ub2e4.",
	},
};

function countActiveSkills(tiers: MasteryTier[], group: string, native: ReadonlySet<string>, extra: ReadonlySet<string>) {
	const active = new Set<string>();
	for (const tier of tiers) {
		if (!tier.key.endsWith("-" + group)) {
			continue;
		}

		for (const row of tier.rows) {
			if (native.has(row.hash) || extra.has(row.hash)) {
				active.add(row.hash);
			}
		}
	}

	return active.size;
}

export function masteryLabel(lang: Lang) {
	return labels[lang].extra;
}

export function ImportSettings({ lang, onImported }: { lang: Lang; onImported: (editor: ImportEditor) => void }) {
	const [busy, setBusy] = useState(false);
	const [error, setError] = useState("");
	const [status, setStatus] = useState<"success" | "ignored" | null>(null);
	const text = labels[lang];
	useEffect(expireStatus, [status]);

	async function chooseTable() {
		setBusy(true);
		setError("");
		setStatus(null);
		try {
			const result = await ImportTable(lang);
			if (result) {
				if (result.editor) {
					onImported(result.editor);
				}

				setStatus(result.ignored ? "ignored" : "success");
			}
		} catch (reason) {
			setError(String(reason));
		} finally {
			setBusy(false);
		}
	}

	function expireStatus() {
		if (!status) {
			return;
		}

		const timer = window.setTimeout(hideStatus, 3000);
		return cancel;

		function cancel() {
			window.clearTimeout(timer);
		}

		function hideStatus() {
			setStatus(null);
		}
	}

	return (
		<section className="flex max-w-3xl flex-col gap-3 border-t pt-4 text-sm">
			<div className="flex items-center justify-between gap-3">
				<span className="font-medium">{text.importTitle}</span>
				<Button variant="outline" disabled={busy} onClick={chooseTable}>
					{busy ? text.loading : text.importButton}
				</Button>
			</div>
			{status && <p role="status">{text[status]}</p>}
			{error && <p role="alert" className="text-destructive">{error}</p>}
		</section>
	);
}

function ExtraMasteriesPanel({ active, lang, charaNames, charaTable }: {
	active: boolean;
	lang: Lang;
	charaNames: Record<string, string>;
	charaTable: CharacterCatalog;
}) {
	const [characters, setCharacters] = useState<MasteryCharacter[]>([]);
	const texts = useLocaleCatalog<MasteryText>("skillboardservice.LoadSkillboard", lang) ?? emptyMasteryText;
	const [selection, setSelection] = useState<Selection>({});
	const [nativeSkills, setNativeSkills] = useState<Selection>({});
	const [rules, setRules] = useState<MasteryRule[]>([]);
	const [values, setValues] = useState<Map<string, (number | null)[]>>(new Map());
	const [error, setError] = useState("");
	const current = useRef<Selection>({});
	const loaded = useRef(false);
	const nativeSnapshot = useRef("");
	const valueSnapshot = useRef("");
	useEffect(load, []);
	useEffect(loadNative, [active]);
	useEffect(loadValues, [active]);

	function load() {
		let cancelled = false;
		void Promise.all([
			loadCatalog<MasteryCharacter[]>("skillboardservice.LoadSkillboardCharacters"),
			loadCatalog<MasteryRule[]>("extras.LoadMasteryRules"),
			LoadExtraMasteries() as Promise<Selection>,
		]).then(receive, report);
		return cancel;

		function cancel() {
			cancelled = true;
		}

		function receive([roster, requirements, options]: [MasteryCharacter[], MasteryRule[], Selection]) {
			if (!cancelled) {
				loaded.current = true;
				current.current = options;
				setCharacters(roster);
				setRules(requirements);
				setSelection(options);
			}
		}

		function report(reason: unknown) {
			if (!cancelled) {
				showError(reason);
			}
		}
	}

	function loadNative() {
		if (!active) {
			return;
		}

		let cancelled = false;
		let timer = 0;
		void refresh();
		return stop;

		async function refresh() {
			try {
				const skills: Selection = await LoadNativeMasteries();
				const snapshot = JSON.stringify(skills);
				if (!cancelled && snapshot !== nativeSnapshot.current) {
					nativeSnapshot.current = snapshot;
					setNativeSkills(skills);
				}
			} catch (reason) {
				if (!cancelled) {
					showError(reason);
				}
			} finally {
				if (!cancelled) {
					timer = window.setTimeout(refresh, 1000);
				}
			}
		}

		function stop() {
			cancelled = true;
			window.clearTimeout(timer);
		}
	}

	function loadValues() {
		if (!active) {
			return;
		}

		let cancelled = false;
		void LoadSkillboardEdits().then(receive, report);
		return stop;

		function receive(edits: MasteryEdit[]) {
			const snapshot = JSON.stringify(edits);
			if (cancelled || snapshot === valueSnapshot.current) {
				return;
			}

			const result = new Map<string, (number | null)[]>();
			for (const edit of edits) {
				result.set(edit.key.toUpperCase(), edit.values);
			}

			valueSnapshot.current = snapshot;
			setValues(result);
		}

		function report(reason: unknown) {
			if (!cancelled) {
				showError(reason);
			}
		}

		function stop() {
			cancelled = true;
		}
	}

	function showError(reason: unknown) {
		setError(String(reason));
	}

	function changeRow(character: string, key: string, checked: boolean) {
		if (!loaded.current || !character || nativeSkills[character]?.includes(key)) {
			return;
		}

		const updated = { ...current.current };
		const selected = new Set(updated[character]);
		if (checked) {
			selected.add(key);
		} else {
			selected.delete(key);
		}

		if (selected.size) {
			updated[character] = [...selected].sort();
		} else {
			delete updated[character];
		}

		current.current = updated;
		setSelection(updated);
		void SaveExtraMasteries(updated).catch(showError);
	}

	function describe(row: MasteryRow, text: string) {
		const groups = [row, ...(row.more ?? [])];
		return text.replace(/<[^>]+>/g, "").replace(/\{(\d+)\}/g, substitute).trim() || row.hash;

		function substitute(token: string, index: string) {
			const position = Number(index);
			const group = groups[Math.floor(position / 10)];
			const slot = position % 10;
			const value = group ? values.get(group.key)?.[slot] ?? group.values[slot] : undefined;
			return value === undefined ? token : String(value);
		}
	}

	function renderPhase(row: MasteryRow, description: string, number: number, active: number, required: number) {
		return (
			<div key={row.hash} className="flex min-h-8 items-center gap-3 border-b py-1.5 text-sm">
				<span className="w-12 shrink-0 text-purple-400" aria-hidden>{"\u2666".repeat(number)}</span>
				<span className="min-w-0 flex-1 whitespace-pre-line">{describe(row, description)}</span>
				<span className="shrink-0 text-muted-foreground">
					{labels[lang].phaseActive} {active}/{required}
				</span>
			</div>
		);
	}

	function renderSkill(character: string, selected: Set<string>, activeInGame: boolean, row: MasteryRow, description: string) {
		const label = describe(row, description);
		return (
			<label key={row.hash} className="flex min-h-8 items-center gap-3 border-b py-1.5 text-sm">
				<Checkbox disabled={!loaded.current || activeInGame} checked={activeInGame || selected.has(row.hash)}
					aria-label={activeInGame ? label + " (" + labels[lang].nativeActive + ")" : label} onCheckedChange={change} />
				<span className="text-slate-300" aria-hidden>{"\u2666".repeat(row.diamonds ?? 0)}</span>
				<span className="min-w-0 flex-1 whitespace-pre-line">{label}</span>
				{activeInGame && <span className="shrink-0 text-muted-foreground">{labels[lang].nativeActive}</span>}
			</label>
		);

		function change(checked: boolean) {
			changeRow(character, row.hash, checked);
		}
	}

	function renderType(character: string, selected: Set<string>, native: Set<string>, type: MasteryType) {
		const titles = texts[type.hash];
		return (
			<AccordionItem key={type.hash} value={type.hash}>
				<AccordionTrigger>{titles?.name || type.hash}</AccordionTrigger>
				<AccordionContent>
					<MasteryContent render={renderContents} />
				</AccordionContent>
			</AccordionItem>
		);

		function renderContents() {
			const phases = [];
			for (let phase = 0; phase < type.rows.length && phase < rules.length; ++phase) {
				const rule = rules[phase];
				const active = countActiveSkills(type.skills, rule.group, native, selected);
				phases.push(renderPhase(type.rows[phase], titles?.rows[phase] ?? "", phase + 1, active, rule.skills));
			}

			let position = type.rows.length;
			const tiers = type.skills.map(renderTier);
			return <>{phases}<Accordion multiple>{tiers}</Accordion></>;

			function renderTier(skill: MasteryTier) {
				const offset = position;
				position += skill.rows.length;
				return (
					<AccordionItem key={skill.key} value={skill.key}>
						<AccordionTrigger>{masteryRankLabel(skill.key, skill.label, lang)}</AccordionTrigger>
						<AccordionContent><MasteryContent render={renderRows} /></AccordionContent>
					</AccordionItem>
				);

				function renderRows() {
					return skill.rows.map(renderRow);
				}

				function renderRow(row: MasteryRow, index: number) {
					return renderSkill(character, selected, native.has(row.hash), row, titles?.rows[offset + index] ?? "");
				}
			}
		}
	}

	function renderCharacter(character: MasteryCharacter) {
		const info = charaTable[character.id];
		if (!info) {
			return null;
		}

		return (
			<AccordionItem key={character.id} value={character.id}>
				<AccordionTrigger>
					<span style={{ color: info.color }}>{charaNames[character.id] || character.id}</span>
				</AccordionTrigger>
				<AccordionContent>
					<MasteryContent render={renderContents} />
				</AccordionContent>
			</AccordionItem>
		);

		function renderContents() {
			const selected = new Set(selection[info.hash]);
			const native = new Set(nativeSkills[info.hash]);
			return <Accordion multiple>{character.types.map(renderCharacterType)}</Accordion>;

			function renderCharacterType(type: MasteryType) {
				return renderType(info.hash, selected, native, type);
			}
		}
	}

	return (
		<div className="page-padding">
			<p className="py-2 text-sm text-muted-foreground">{labels[lang].apply}</p>
			{!Object.keys(nativeSkills).length && <p className="pb-2 text-sm text-muted-foreground">{labels[lang].nativeUnavailable}</p>}
			{error && <p role="alert" className="text-sm text-destructive">{error}</p>}
			<Accordion multiple>{characters.map(renderCharacter)}</Accordion>
		</div>
	);
}

function MasteryContent({render}: {render: () => ReactNode}) {
	return render();
}

export const ExtraMasteries = memo(ExtraMasteriesPanel);
