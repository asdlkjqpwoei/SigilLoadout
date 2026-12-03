import { useEffect, useRef, useState } from "react";
import { Accordion, AccordionContent, AccordionItem, AccordionTrigger } from "@/components/ui/accordion";
import { Button } from "@/components/ui/button";
import { Checkbox } from "@/components/ui/checkbox";
import type { Lang } from "@/lib/lang";
import { ChooseHotkey, GetHotkey, ImportTable, ImportSummary, LoadExtraMasteries, LoadMasteryRules, LoadNativeMasteries, SaveExtraMasteries } from "../../bindings/sigilloadout/service/extras";
import { LoadSkillboard, LoadSkillboardCharacters, LoadSkillboardEdits } from "../../bindings/sigilloadout/service/skillboardservice";

type MasteryParams = { key: string; values: number[] };
type MasteryRow = MasteryParams & { hash: string; diamonds?: number; more?: MasteryParams[] };
type MasteryTier = { key: string; label: string; rows: MasteryRow[] };
type MasteryType = { hash: string; rows: MasteryRow[]; skills: MasteryTier[] };
type MasteryRule = { skills: number };
type MasteryEdit = { key: string; values: (number | null)[] };
type MasteryCharacter = { id: string; types: MasteryType[] };
type MasteryText = Record<string, { name: string; rows: string[] }>;
type Selection = Record<string, string[]>;
type CharacterCatalog = Record<string, { hash: string; color: string }>;
export type ImportEditor = "actions" | "limitBonus" | "sigilEditor" | "skillboard";

type ImportField = { row: number; offset: string; original: string; value: string };
type ImportReport = { tables: Record<string, number>; actions: string[]; details: Record<string, ImportField[]>; editor?: ImportEditor };

const labels = {
	zh: {
		extra: "\u989d\u5916\u4e13\u7cbe", importTitle: "\u5bfc\u5165\u5df2\u4fee\u6539\u6570\u636e\u8868",
		importButton: "\u9009\u62e9\u6570\u636e\u8868", loading: "\u6b63\u5728\u5bfc\u5165...", hotkey: "\u6e38\u620f\u5185\u5feb\u6377\u952e",
		apply: "\u6e38\u620f\u91cd\u7b97\u89d2\u8272\u72b6\u6001\u65f6\u751f\u6548\u3002\u9636\u6bb5\u6761\u4ef6\u4f1a\u5408\u8ba1\u6e38\u620f\u5185\u548c\u989d\u5916\u6fc0\u6d3b\u7684\u6280\u80fd\u3002",
		nativeActive: "\u6e38\u620f\u5185\u5df2\u6fc0\u6d3b", phaseRequired: "\u6240\u9700\u5df2\u6fc0\u6d3b\u6280\u80fd",
		nativeUnavailable: "\u8f7d\u5165\u6e38\u620f\u5b58\u6863\u540e\u53ef\u67e5\u770b\u5df2\u6fc0\u6d3b\u7684\u4e13\u7cbe\u3002",
		restart: "\u5bfc\u5165\u540e\u91cd\u542f\u6e38\u620f\u4ee5\u52a0\u8f7d\u5168\u90e8\u8868\u3002",
		editors: "\u5bfc\u5165\u503c\u5df2\u5199\u5165\u5bf9\u5e94\u7f16\u8f91\u9875\u3002",
		field: "\u6392\u5217\u53f7 / \u5b57\u8282\u504f\u79fb", original: "\u539f\u503c", value: "\u5bfc\u5165\u503c",
	},
	en: {
		extra: "Extra Masteries", importTitle: "Import modified tables",
		importButton: "Choose data table", loading: "Importing...", hotkey: "In-game shortcut",
		apply: "Selections apply when the game rebuilds the character state. Phase requirements count both in-game and extra skills.",
		nativeActive: "Active in game", phaseRequired: "Active skills required",
		nativeUnavailable: "Load a game save to see its active masteries.",
		restart: "Restart the game to load all imported tables.",
		editors: "Imported values appear in their editors.",
		field: "Row / byte offset", original: "Original", value: "Imported",
	},
	ja: {
		extra: "\u8ffd\u52a0\u30de\u30b9\u30bf\u30ea\u30fc", importTitle: "\u5909\u66f4\u6e08\u307f\u30c6\u30fc\u30d6\u30eb\u306e\u30a4\u30f3\u30dd\u30fc\u30c8",
		importButton: "\u30c7\u30fc\u30bf\u30c6\u30fc\u30d6\u30eb\u3092\u9078\u629e", loading: "\u30a4\u30f3\u30dd\u30fc\u30c8\u4e2d...", hotkey: "\u30b7\u30e7\u30fc\u30c8\u30ab\u30c3\u30c8",
		apply: "\u30ad\u30e3\u30e9\u30af\u30bf\u30fc\u306e\u72b6\u614b\u66f4\u65b0\u6642\u306b\u53cd\u6620\u3055\u308c\u307e\u3059\u3002\u6bb5\u968e\u306b\u306f\u30b2\u30fc\u30e0\u5185\u3068\u8ffd\u52a0\u306e\u30b9\u30ad\u30eb\u304c\u7b97\u5165\u3055\u308c\u307e\u3059\u3002",
		nativeActive: "\u30b2\u30fc\u30e0\u5185\u3067\u6709\u52b9", phaseRequired: "\u5fc5\u8981\u306a\u6709\u52b9\u30b9\u30ad\u30eb\u6570",
		nativeUnavailable: "\u30bb\u30fc\u30d6\u30c7\u30fc\u30bf\u3092\u30ed\u30fc\u30c9\u3059\u308b\u3068\u6709\u52b9\u306a\u30de\u30b9\u30bf\u30ea\u30fc\u304c\u8868\u793a\u3055\u308c\u307e\u3059\u3002",
		restart: "\u30b2\u30fc\u30e0\u3092\u518d\u8d77\u52d5\u3057\u3066\u304f\u3060\u3055\u3044\u3002",
		editors: "\u30a4\u30f3\u30dd\u30fc\u30c8\u3057\u305f\u5024\u306f\u5404\u7de8\u96c6\u30da\u30fc\u30b8\u3067\u78ba\u8a8d\u3067\u304d\u307e\u3059\u3002",
		field: "\u884c / \u30d0\u30a4\u30c8\u4f4d\u7f6e", original: "\u5143\u306e\u5024", value: "\u53d6\u8fbc\u5024",
	},
	ko: {
		extra: "\ucd94\uac00 \ud2b9\ud654", importTitle: "\uc218\uc815\ud55c \ud14c\uc774\ube14 \uac00\uc838\uc624\uae30",
		importButton: "\ub370\uc774\ud130 \ud14c\uc774\ube14 \uc120\ud0dd", loading: "\uac00\uc838\uc624\ub294 \uc911...", hotkey: "\uac8c\uc784 \ub2e8\ucd95\ud0a4",
		apply: "\uce90\ub9ad\ud130 \uc0c1\ud0dc\uac00 \uac31\uc2e0\ub420 \ub54c \uc801\uc6a9\ub429\ub2c8\ub2e4. \ub2e8\uacc4 \uc870\uac74\uc740 \uac8c\uc784 \ub0b4 \ubc0f \ucd94\uac00 \uc2a4\ud0ac\uc744 \ud569\uc0b0\ud569\ub2c8\ub2e4.",
		nativeActive: "\uac8c\uc784\uc5d0\uc11c \ud65c\uc131\ud654\ub428", phaseRequired: "\ud544\uc694\ud55c \ud65c\uc131 \uc2a4\ud0ac",
		nativeUnavailable: "\uc800\uc7a5 \ub370\uc774\ud130\ub97c \ubd88\ub7ec\uc624\uba74 \ud65c\uc131 \ud2b9\ud654\ub97c \ubcfc \uc218 \uc788\uc2b5\ub2c8\ub2e4.",
		restart: "\uac8c\uc784\uc744 \ub2e4\uc2dc \uc2dc\uc791\ud558\uc138\uc694.",
		editors: "\uac00\uc838\uc628 \uac12\uc740 \ud3b8\uc9d1 \ud398\uc774\uc9c0\uc5d0\uc11c \ud655\uc778\ud560 \uc218 \uc788\uc2b5\ub2c8\ub2e4.",
		field: "\ud589 / \ubc14\uc774\ud2b8 \uc704\uce58", original: "\uc6d0\ubcf8", value: "\uac00\uc838\uc628 \uac12",
	},
};

export function masteryLabel(lang: Lang) {
	return labels[lang].extra;
}

export function ImportSettings({ lang, onImported }: { lang: Lang; onImported: (editor: ImportEditor) => void }) {
	const [busy, setBusy] = useState(false);
	const [report, setReport] = useState<ImportReport | null>(null);
	const [error, setError] = useState("");
	const [key, setKey] = useState(112);
	const text = labels[lang];
	useEffect(load, []);

	function load() {
		void ImportSummary().then(setReport, showError);
		void GetHotkey().then(setKey, showError);
	}

	function showError(reason: unknown) {
		setError(String(reason));
	}

	async function chooseTable() {
		setBusy(true);
		setError("");
		try {
			const result = await ImportTable();
			if (result) {
				setReport(result);
				if (result.editor) {
					onImported(result.editor);
				}
			}
		} catch (reason) {
			showError(reason);
		} finally {
			setBusy(false);
		}
	}

	async function changeKey(event: React.ChangeEvent<HTMLSelectElement>) {
		try {
			setKey(await ChooseHotkey(Number(event.target.value)));
		} catch (reason) {
			showError(reason);
		}
	}

	function renderReport() {
		if (!report || (!Object.keys(report.tables).length && !report.actions.length)) {
			return null;
		}

		const paths = [];
		for (const [name, count] of Object.entries(report.tables)) {
			const title = <>{name} ({count})</>;
			const fields = report.details[name];
			if (fields?.length) {
				paths.push(<li key={name}><details><summary className="cursor-pointer">{title}</summary>{renderFields(fields)}</details></li>);
			} else {
				paths.push(<li key={name}>{title}</li>);
			}
		}

		for (const name of report.actions) {
			paths.push(<li key={name}>{name}</li>);
		}

		return <><p>{text.editors} {text.restart}</p><ul className="list-disc pl-5">{paths}</ul></>;
	}

	function renderFields(fields: ImportField[]) {
		const rows = [];
		for (const field of fields) {
			rows.push(
				<tr key={`${field.row}-${field.offset}`} className="border-t">
					<td>{field.row} / {field.offset}</td><td>{field.original}</td><td>{field.value}</td>
				</tr>,
			);
		}

		return (
			<table className="w-full text-left">
				<thead><tr><th>{text.field}</th><th>{text.original}</th><th>{text.value}</th></tr></thead>
				<tbody className="font-mono">{rows}</tbody>
			</table>
		);
	}

	const keys = [];
	for (let value = 112; value <= 123; ++value) {
		keys.push(<option key={value} value={value}>F{value - 111}</option>);
	}

	return (
		<section className="flex max-w-3xl flex-col gap-3 border-t pt-4 text-sm">
			<div className="flex items-center justify-between gap-3">
				<span className="font-medium">{text.importTitle}</span>
				<Button variant="outline" disabled={busy} onClick={chooseTable}>
					{busy ? text.loading : text.importButton}
				</Button>
			</div>
			{renderReport()}
			<label className="flex items-center justify-between gap-3">
				{text.hotkey}
				<select className="rounded-md border bg-background px-2 py-1" value={key} onChange={changeKey}>{keys}</select>
			</label>
			{error && <p role="alert" className="text-destructive">{error}</p>}
		</section>
	);
}

export function ExtraMasteries({ active, lang, charaNames, charaTable }: {
	active: boolean;
	lang: Lang;
	charaNames: Record<string, string>;
	charaTable: CharacterCatalog;
}) {
	const [characters, setCharacters] = useState<MasteryCharacter[]>([]);
	const [texts, setTexts] = useState<MasteryText>({});
	const [selection, setSelection] = useState<Selection>({});
	const [nativeSkills, setNativeSkills] = useState<Selection>({});
	const [rules, setRules] = useState<MasteryRule[]>([]);
	const [values, setValues] = useState<Map<string, (number | null)[]>>(new Map());
	const [error, setError] = useState("");
	const current = useRef<Selection>({});
	const loaded = useRef(false);
	useEffect(load, [active]);
	useEffect(loadNative, [active]);
	useEffect(loadTexts, [active, lang]);
	useEffect(loadValues, [active]);

	function load() {
		if (active && !loaded.current) {
			void LoadSkillboardCharacters().then(setCharacters, showError);
			void LoadMasteryRules().then(setRules, showError);
			void LoadExtraMasteries().then(receiveSelection, showError);
		}
	}

	function loadTexts() {
		if (active) {
			void LoadSkillboard(lang).then(setTexts, showError);
		}
	}

	function loadNative() {
		if (!active) {
			return;
		}

		let cancelled = false;
		let timer = 0;
		let received = "";
		void refresh();
		return stop;

		async function refresh() {
			try {
				const skills: Selection = await LoadNativeMasteries();
				const snapshot = JSON.stringify(skills);
				if (!cancelled && snapshot !== received) {
					received = snapshot;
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
		if (active) {
			void LoadSkillboardEdits().then(receiveValues, showError);
		}
	}

	function receiveSelection(value: Selection) {
		loaded.current = true;
		current.current = value;
		setSelection(value);
	}

	function receiveValues(edits: MasteryEdit[]) {
		const result = new Map<string, (number | null)[]>();
		for (const edit of edits) {
			result.set(edit.key.toUpperCase(), edit.values);
		}

		setValues(result);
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

	function renderPhase(row: MasteryRow, description: string, number: number, required: number) {
		return (
			<div key={row.hash} className="flex min-h-8 items-center gap-3 border-b py-1.5 text-sm">
				<span className="w-12 shrink-0 text-purple-400" aria-hidden>{"\u2666".repeat(number)}</span>
				<span className="min-w-0 flex-1 whitespace-pre-line">{describe(row, description)}</span>
				<span className="shrink-0 text-muted-foreground">
					{labels[lang].phaseRequired} {required}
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
		const phases = [];
		for (let phase = 0; phase < type.rows.length && phase < rules.length; ++phase) {
			phases.push(renderPhase(type.rows[phase], titles?.rows[phase] ?? "", phase + 1, rules[phase].skills));
		}

		let position = type.rows.length;

		const tiers = [];
		for (const skill of type.skills) {
			const rows = [];
			for (const row of skill.rows) {
				rows.push(renderSkill(character, selected, native.has(row.hash), row, titles?.rows[position++] ?? ""));
			}

			tiers.push(
				<AccordionItem key={skill.key} value={skill.key}>
					<AccordionTrigger>{skill.label}</AccordionTrigger>
					<AccordionContent>{rows}</AccordionContent>
				</AccordionItem>,
			);
		}

		return (
			<AccordionItem key={type.hash} value={type.hash}>
				<AccordionTrigger>{titles?.name || type.hash}</AccordionTrigger>
				<AccordionContent>
					{phases}
					<Accordion multiple>{tiers}</Accordion>
				</AccordionContent>
			</AccordionItem>
		);
	}

	function renderCharacter(character: MasteryCharacter) {
		const info = charaTable[character.id];
		if (!info) {
			return null;
		}

		const selected = new Set(selection[info.hash]);
		const native = new Set(nativeSkills[info.hash]);
		return (
			<AccordionItem key={character.id} value={character.id}>
				<AccordionTrigger>
					<span style={{ color: info.color }}>{charaNames[character.id] || character.id}</span>
				</AccordionTrigger>
				<AccordionContent>
					<Accordion multiple>
						{character.types.map(renderCharacterType)}
					</Accordion>
				</AccordionContent>
			</AccordionItem>
		);

		function renderCharacterType(type: MasteryType) {
			return renderType(info.hash, selected, native, type);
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
