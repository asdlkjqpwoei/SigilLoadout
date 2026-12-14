const endpoints = {
	actionsservice: "ActionIDs Deploy DeployMissingTracks ListCharacters ListFsm ListGlobalParams ListHiddenMotions ListTracks LoadActionNames LoadBuffs LoadCharacterActions LoadFlags LoadFlagsOriginal LoadFsm LoadGlobalParam LoadParamLabels LoadStatusCatalog LoadTrack LoadTrackOriginal LoadWorkspace Path SaveActions SaveFlags SaveGlobalParam SaveTracks SetActionIDs SetCharacter",
	editservice: "LoadEdits SaveEdits SkillMap SkillTable",
	gameservice: "DetectGameDirAuto GameDirInfo MotInfo MotScale PickGameExe ScaleMotRootMotion SetGameDir",
	limitbonusservice: "Characters LoadLimitBonus LoadLimitBonusCharacters LoadLimitBonusEdits SaveLimitBonusEdits",
	loadoutservice: "CharaNames GemNames LoadConfig LoadExclusives LoadSigils SaveLoadout",
	shellservice: "MinimiseApp SetTrayExitLabel",
	skillboardservice: "LoadSkillboard LoadSkillboardCharacters LoadSkillboardEdits SaveSkillboardEdits",
	extras: "ImportTable LoadExtraMasteries LoadMasteryRules LoadNativeMasteries SaveExtraMasteries",
};

function preparePresentation(frontend) {
	const upstream = build.source;
	const integration = build.integration;
	copyBuildFile(join(upstream, "index.html"), join(frontend, "index.html"));
	const source = join(upstream, "src");
	for (const file of listBuildFiles(source)) {
		if (includePresentationFile(file)) {
			copyBuildFile(file, join(frontend, "src", file.slice(source.length + 1)));
		}
	}

	copyBuildFile(join(integration, "Extras.tsx"), join(frontend, "src", "components", "Extras.tsx"));
	copyBuildFile(join(integration, "ActionColumnWidths.ts"), join(frontend, "src", "components", "actions-table", "ActionColumnWidths.ts"));
	copyBuildFile(join(integration, "Locale.ts"), join(frontend, "src", "lib", "Locale.ts"));
	copyBuildFile(join(integration, "Startup.ts"), join(frontend, "src", "Startup.ts"));
	copyBuildFile(join(integration, "ToolbarFit.ts"), join(frontend, "src", "ToolbarFit.ts"));
	const bindings = join(frontend, "bindings", "sigilloadout", "service");
	copyBuildFile(join(integration, "Bridge.ts"), join(frontend, "bindings", "Bridge.ts"));
	copyBuildFile(join(integration, "Models.ts"), join(bindings, "models.ts"));

	for (const [service, methods] of Object.entries(endpoints)) {
		const lines = ['import { call } from "../../Bridge";'];
		for (const name of methods.split(" ")) {
			lines.push("", "export function " + name + "(...args: unknown[]): Promise<any> {",
				'\treturn call("' + service + "." + name + '", args);', "}");
		}

		writeText(join(bindings, service + ".ts"), lines.join("\n"));
	}

	editText(join(frontend, "src", "App.tsx"), patchApp);
	editText(join(frontend, "src", "components", "ActionsPanel.tsx"), patchActionsPanel);
	editText(join(frontend, "src", "components", "actions-table", "useClipboardHistory.ts"), patchClipboardHistory);
	editText(join(frontend, "src", "components", "actions-table", "useColumnMeasure.ts"), patchColumnMeasure);
	editText(join(frontend, "src", "components", "GlobalParamList.tsx"), patchGlobalParamList);
	editText(join(frontend, "src", "components", "GlobalParamPanel.tsx"), patchGlobalParamPanel);
	editText(join(frontend, "src", "components", "SettingsPanel.tsx"), patchSettings);
	editText(join(frontend, "src", "components", "SkillboardPanel.tsx"), patchSkillboardPanel);
	editText(join(frontend, "src", "components", "SupportEffectEditor.tsx"), patchSupportEffectEditor);
	editText(join(frontend, "src", "lib", "limitbonus.ts"), patchCaptainLists);
	editText(join(frontend, "src", "lib", "messages.ts"), patchMessages);
	editText(join(frontend, "src", "lib", "model.ts"), patchModel);
	editText(join(frontend, "src", "lib", "paramlabels.ts"), patchParamLabels);
	editText(join(frontend, "src", "main.tsx"), patchMain);
	editText(join(frontend, "src", "style.css"), patchStyleSources);
}

function includePresentationFile(path) {
	return !/\.test\.tsx?$|[/\\](?:testkit\.tsx|test-setup\.ts)$/.test(path);
}

function editText(file, transform) {
	const before = readBuildFile(file).replace(/\r\n/g, "\n");
	writeText(file, transform(before));
}

function join(base, ...parts) {
	return resolveBuildPath(base, parts.join("/"));
}

function patchActionsPanel(source) {
	source = replaceRequired(source, "LoadCharacterActions, Path, ActionIDs, SetActionIDs, SetCharacter, ListCharacters, Deploy, LoadStatusCatalog",
		"LoadWorkspace, SetActionIDs, SetCharacter, Deploy");
	source = replaceRequired(source, 'import type {Lang} from "@/lib/lang"',
		'import type {Lang} from "@/lib/lang"\nimport {actionDisplayRow, useLocaleCatalog} from "@/lib/Locale"');
	source = replaceRequired(source, '    const visibleRows = useMemo(\n        () => rows.filter((row) => matchesIdsFilter(row.originals, idsText)),\n        [rows, idsText],\n    )',
		`\tconst actionNames = useLocaleCatalog<Record<string, string>>(lang === "zh" ? null : "actionsservice.LoadActionNames", lang)
	const visibleRows = useMemo(displayRows, [rows, idsText, lang, actionNames])

	function displayRows() {
		const result: ActionRow[] = []
		for (const entry of rows) {
			if (matchesIdsFilter(entry.originals, idsText)) {
				result.push(actionDisplayRow(entry, lang, actionNames))
			}
		}

		return result
	}`);
	source = replaceRange(source, "    const [statusCatalog, setStatusCatalog]", "    const [effectTarget,",
		'\tconst statusCatalog = useLocaleCatalog<StatusCatalog>("actionsservice.LoadStatusCatalog", lang)\n');
	source = replaceRange(source, "        const [path, codes, ids] = await Promise.all", "        setRows(loaded.map(toActionRow))",
		'\t\tconst snapshot = await LoadWorkspace()\n' +
		'\t\tsetCharCode(charCodeOf(snapshot.path ?? ""))\n' +
		'\t\tsetCharacters(snapshot.characters ?? [])\n' +
		'\t\tsetIdsText(snapshot.ids ?? "")\n' +
		'\t\tsetIdsApplied(snapshot.ids ?? "")\n' +
		'\t\tconst loaded: Parameters<typeof toActionRow>[0][] = snapshot.rows ?? []\n' +
		'\t\tif (snapshot.error) {\n\t\t\tconsole.error(snapshot.error)\n\t\t}\n\n');
	source = replaceRequired(source, '<GlobalParamList\n', '<GlobalParamList\n\t\t\t\t\t\tlang={lang}\n');
	return replaceRequired(source, '<GlobalParamPanel\n', '<GlobalParamPanel\n\t\t\t\t\t\t\tlang={lang}\n');
}

function patchApp(source) {
	source = replaceRequired(source, 'import {useCallback,', 'import {lazy, startTransition, Suspense, useCallback,');
	source = replaceRequired(source, 'import {LoadSigils, LoadConfig, SaveLoadout, LoadExclusives, GemNames, CharaNames}',
		'import {SaveLoadout, GemNames, CharaNames}');
	source = replaceRequired(source, 'import {MinimiseApp, SetTrayExitLabel}', 'import {MinimiseApp}');
	source = replaceRequired(source, 'import {Characters} from "../bindings/sigilloadout/service/limitbonusservice"\n', '');
	source = replaceRequired(source, 'LANGS, LANG_LABEL, initialLang, type Lang', 'LANGS, LANG_LABEL, type Lang');
	source = replaceRequired(source, 'import {ActionsPanel} from "@/components/ActionsPanel"',
		'import {TableSkeleton} from "@/components/actions-table/TableSkeleton"');
	source = replaceRequired(source, 'import type {CharaTable} from "@/lib/chara"',
		'import {prepareEditors, type LoadoutFailure, type LoadoutLabels, type StartupData} from "./Startup"\nimport {useToolbarFit} from "./ToolbarFit"\nimport {masteryTitle} from "@/lib/Locale"');
	source = replaceRequired(source, '    configToSlots,\n    itemRowsOf,\n    padSlots,\n    parseExclusiveTable,\n    parseSigilRows,\n    sanitizeExclusiveState,\n    skillTableOf,\n', '');
	source = replaceRequired(source, '    type Exclusive,\n    type ExclusiveState,\n    type Sigil,\n    type Slot,\n    type Skill',
		'\ttype ExclusiveState,\n\ttype Slot');
	source = replaceRequired(source, 'import {SettingsPanel}', 'import {ExtraMasteries, masteryLabel, type ImportEditor} from "@/components/Extras"\nimport {SettingsPanel}');
	source = replaceRequired(source, 'type Failure = { kind: "sigil" | "config" | "exclusive" | "save" | "tables"; error?: unknown }',
		'type Failure = LoadoutFailure');
	source = replaceRange(source, 'const nameCache = new Map<Lang,', '    const t = messages[lang]',
		`const nameCache = new Map<Lang, LoadoutLabels>()
const ActionsPanel = lazy(loadActionsPanel)

async function loadActionsPanel() {
	const {ActionsPanel} = await import("@/components/ActionsPanel")
	return {default: ActionsPanel}
}

export default function App({startup}: {startup: StartupData}) {
	const {charaTable, exclusiveTable, loadoutRead, sigils, skills} = startup
	const [slots, setSlots] = useState(startup.slots)
	const [failure, setFailure] = useState<Failure | null>(startup.failure)
	const [tab, setTab] = useState<TabKey>("general")
	const [visited, setVisited] = useState(new Set<TabKey>(["general"]))
	const [exclusiveState, setExclusiveState] = useState(startup.exclusiveState)
	const [lang, setLang] = useState(startup.lang)
	const toolbar = useRef<HTMLDivElement>(null)
	useToolbarFit(toolbar, lang)
	useEffect(warmEditors, [lang])
	const [labels, setLabels] = useState(startup.labels)
	const {names, charas: charaNames} = labels
	const [editorRevision, setEditorRevision] = useState<Partial<Record<ImportEditor, number>>>({})

	function warmEditors() {
		return prepareEditors(lang, loadActionsPanel)
	}

	function refreshEditor(editor: ImportEditor) {
		setEditorRevision(nextRevision)

		function nextRevision(revisions: Partial<Record<ImportEditor, number>>) {
			return { ...revisions, [editor]: (revisions[editor] ?? 0) + 1 }
		}
	}

	function selectTab(value: unknown) {
		const next = value as TabKey
		setTab(next)
		if (!visited.has(next)) {
			startTransition(markVisited)
		}

		function markVisited() {
			setVisited(visit)
		}

		function visit(current: Set<TabKey>) {
			return current.has(next) ? current : new Set([...current, next])
		}
	}

`);
	source = replaceRange(source, '    useEffect(() => {\n        void (async () => {', '    const updateSlot = useCallback(',
		`	useEffect(loadLabels, [lang, startup])

	function loadLabels() {
		const cached = lang === startup.lang ? startup.labels : nameCache.get(lang)
		if (cached) {
			setLabels(cached)
			return
		}

		let active = true
		void Promise.all([GemNames(lang), CharaNames(lang)]).then(cacheLabels, clearLabels)
		return cancel

		function cacheLabels([gems, charas]: [Record<string, string>, Record<string, string>]) {
			const entry = {names: gems ?? {}, charas: charas ?? {}}
			nameCache.set(lang, entry)
			if (active) {
				setLabels(entry)
			}
		}

		function clearLabels() {
			if (active) {
				setLabels({names: {}, charas: {}})
			}
		}

		function cancel() {
			active = false
		}
	}

`);
	source = replaceRange(source, '        [edit]\n    )\n\n    /**\n', '    const allEnabled =', '        [edit]\n    )\n\n');
	source = replaceRequired(source, 'onValueChange={(v) => setTab(v as TabKey)}', 'onValueChange={selectTab}');
	source = replaceRequired(source, 'className="flex h-[60px] shrink-0 flex-col justify-center border-b bg-background px-4"',
		'className="flex min-h-[60px] shrink-0 flex-col justify-center border-b bg-background px-4 py-2"');
	source = replaceRequired(source, '<div className="flex items-center justify-between gap-3">\n                        <TabsList>',
		'<div ref={toolbar} className="sigil-toolbar">\n                        <TabsList>');
	source = replaceRequired(source, '<ActionsPanel t={t}', '<ActionsPanel key={editorRevision.actions} t={t}');
	source = replaceRequired(source, '<ActionsPanel key={editorRevision.actions} t={t} lang={lang} charaNames={charaNames} charaTable={charaTable} />',
		'{visited.has("actions") ? <Suspense fallback={<TableSkeleton />}>\n\t\t\t\t\t\t<ActionsPanel key={editorRevision.actions} t={t} lang={lang} charaNames={charaNames} charaTable={charaTable} />\n\t\t\t\t\t</Suspense> : <TableSkeleton />}');
	source = replaceRequired(source, '<LimitBonusEditorPanel lang={lang}', '<LimitBonusEditorPanel key={editorRevision.limitBonus} lang={lang}');
	source = replaceRequired(source, '<SigilEditorPanel lang={lang}', '<SigilEditorPanel key={editorRevision.sigilEditor} lang={lang}');
	source = replaceRequired(source, '<SkillboardPanel lang={lang} charaNames={charaNames} charaTable={charaTable} />',
		'{visited.has("skillboard") && <SkillboardPanel key={editorRevision.skillboard} lang={lang} charaNames={charaNames} charaTable={charaTable} />}');
	source = replaceRequired(source, '"actions" | "settings"', '"actions" | "extraMasteries" | "settings"');
	source = replaceRequired(source, '<TabsTrigger value="settings">', '<TabsTrigger value="extraMasteries">{masteryLabel(lang)}</TabsTrigger>\n\t\t\t\t\t\t\t<TabsTrigger value="settings">');
	source = replaceRequired(source, '{t.tabSkillboard}</TabsTrigger>', '{masteryTitle(lang, t.tabSkillboard)}</TabsTrigger>');
	source = replaceRequired(source, '<TabsContent value="settings"', '<TabsContent value="extraMasteries" keepMounted className="min-h-0 flex-1 overflow-auto">\n\t\t\t\t\t{visited.has("extraMasteries") && <ExtraMasteries active={tab === "extraMasteries"} lang={lang} charaNames={charaNames} charaTable={charaTable} />}\n\t\t\t\t</TabsContent>\n\t\t\t\t<TabsContent value="settings"');
	for (const tab of ["actions", "exclusive", "extraMasteries", "limitBonus", "settings", "sigilEditor", "skillboard"]) {
		const anchor = `<TabsContent value="${tab}" keepMounted`;
		source = replaceRequired(source, anchor, `${anchor}={visited.has("${tab}")}`);
	}

	return replaceRequired(source, '<SettingsPanel t={t} />', '<SettingsPanel t={t} lang={lang} onImported={refreshEditor} />');
}

function patchCaptainLists(source) {
	const check = "if (seen.has(sameContent)) return false";
	const occurrences = source.split(check).length - 1;
	if (occurrences !== 2) {
		throw new Error("The character deduplication rules changed upstream.");
	}

	return source.replaceAll(check,
		'if (seen.has(sameContent) && character.id !== "PL0000" && character.id !== "PL0100") {\n\t\t\treturn false\n\t\t}');
}

function patchClipboardHistory(source) {
	const push = "undoRef.current.push(";
	if (source.split(push).length - 1 !== 3) {
		throw new Error("The action table undo operations changed upstream.");
	}

	// Preserve an entire paste as one undo step, even when it alone exceeds the cell budget.
	return source.replaceAll(push, "recordUndo(undoRef.current, ") + `
function recordUndo(history: UndoEntry[][], step: UndoEntry[]) {
	history.push(step)
	let cells = step.length
	for (let index = history.length - 2; index >= 0; --index) {
		cells += history[index].length
		if (history.length - index > 100 || cells > 50_000) {
			history.splice(0, index + 1)
			break
		}
	}
}
`;
}

function patchColumnMeasure(source) {
	source = replaceRequired(source, 'import type {ColumnSizingState} from "@tanstack/react-table"',
		'import type {ColumnSizingState} from "@tanstack/react-table"\nimport {measureActionColumns} from "./ActionColumnWidths"');
	const first = source.indexOf('        const ruler = document.createElement("span")');
	const last = source.indexOf("        ruler.remove()", first);
	if (first < 0 || last < 0) {
		throw new Error("The action column measurement changed upstream.");
	}

	return source.slice(0, first) + "        const sizes = measureActionColumns(el, ths, fixedWidths, layoutScale)" +
		source.slice(last + "        ruler.remove()".length);
}

function patchGlobalParamList(source) {
	source = replaceRequired(source, 'import {loadParamLabels, paramTableLabel} from "@/lib/paramlabels"',
		'import {paramTableLabel} from "@/lib/paramlabels"\nimport {useLocaleCatalog} from "@/lib/Locale"\nimport type {Lang} from "@/lib/lang"');
	source = replaceRequired(source, 'GlobalParamList({onOpen, selected, onLoaded, className}: {', 'GlobalParamList({onOpen, selected, onLoaded, className, lang}: {\n\tlang: Lang');
	source = replaceRequired(source, '    const [labels, setLabels] = useState<ParamLabels | null>(null)',
		'\tconst labels = useLocaleCatalog<ParamLabels>("actionsservice.LoadParamLabels", lang)');
	source = replaceRange(source, '            try {\n                const loaded = await loadParamLabels()', '            try {\n                const names =', '');
	return source;
}

function patchGlobalParamPanel(source) {
	source = replaceRequired(source, 'import {LoadConfig} from "../../bindings/sigilloadout/service/loadoutservice"\n', '');
	source = replaceRequired(source, 'import {messages, type Messages}', 'import {messages}');
	source = replaceRequired(source, 'import {LANGS, initialLang, type Lang}', 'import type {Lang}');
	source = replaceRequired(source, 'import {loadParamLabels, paramFieldLabel, paramFieldLabelParts} from "@/lib/paramlabels"',
		'import {paramFieldLabel, paramFieldLabelParts} from "@/lib/paramlabels"\nimport {useLocaleCatalog} from "@/lib/Locale"');
	source = replaceRequired(source, 'GlobalParamPanel({table, onDirtyChange, onSaveReady}: {', 'GlobalParamPanel({table, onDirtyChange, onSaveReady, lang}: {\n\tlang: Lang');
	source = replaceRequired(source, '    const [t, setT] = useState<Messages | null>(null)', '\tconst t = messages[lang]');
	source = replaceRequired(source, '    const [labels, setLabels] = useState<ParamLabels | null>(null)',
		'\tconst labels = useLocaleCatalog<ParamLabels>("actionsservice.LoadParamLabels", lang)');
	source = replaceRequired(source, '{isBoolField(field) ? (',
		'{field.kind === "readonly" ? <td className="border-b px-2 py-1 text-muted-foreground">{field.original}</td> : isBoolField(field) ? (');
	return replaceRange(source, '            try {\n                const loaded = await loadParamLabels()', '            try {\n                const rows =', '');
}

function patchMain(source) {
	source = replaceRequired(source, 'import { createRoot } from "react-dom/client"',
		'import { useEffect } from "react"\nimport { createRoot } from "react-dom/client"');
	source = replaceRequired(source, 'import App from "./App"',
		'import App from "./App"\nimport { loadStartup, presentAfterPaint, type StartupData } from "./Startup"');
	return replaceRequired(source,
		'createRoot(document.getElementById("app")!).render(\n    <ErrorBoundary>\n        <App />\n    </ErrorBoundary>\n)',
		`void startApp()

async function startApp() {
	const startup = await loadStartup()
	document.documentElement.lang = startup.lang
	createRoot(document.getElementById("app")!).render(<Desktop startup={startup} />)
}

function Desktop({startup}: {startup: StartupData}) {
	useEffect(presentAfterPaint, [])
	return (
		<ErrorBoundary>
			<App startup={startup} />
		</ErrorBoundary>
	)
}`);
}

function patchModel(source) {
	return replaceRequired(source, 'parseSigilRows(json: string): SigilRow[] {\n    const parsed = JSON.parse(json) as { sigils?: SigilRow[] }',
		'parseSigilRows(value: string | { sigils?: SigilRow[] }): SigilRow[] {\n\tconst parsed = typeof value === "string" ? JSON.parse(value) as { sigils?: SigilRow[] } : value');
}

function patchMessages(source) {
	const names = [
		"\u5168\u5c40\u53c2\u6570",
		"Global Parameters",
		"\u5171\u901a\u30d1\u30e9\u30e1\u30fc\u30bf",
		"\uc804\uc5ed \ud30c\ub77c\ubbf8\ud130",
	];
	let index = 0;
	const result = source.replace(/^([ \t]+globalParams: )"[^"]+"/gm, rename);
	if (index !== names.length) {
		throw new Error("The global parameter button translations changed upstream.");
	}

	return result;

	function rename(_entry, prefix) {
		return prefix + JSON.stringify(names[index++]);
	}
}

function patchParamLabels(source) {
	source = replaceRequired(source, 'import {LoadParamLabels} from "../../bindings/sigilloadout/service/actionsservice"\n', '');
	source = replaceRequired(source, 'const name = part.replace(/\\[\\d+\\]$/, "")',
		'const name = part.replace(/#\\d+$/, "").replace(/\\[\\d+\\]$/, "")');
	return replaceRange(source, '\n/**', 'export function paramTableLabel(', '\n');
}

function patchSettings(source) {
	source = 'import {ImportSettings, type ImportEditor} from "@/components/Extras"\nimport type {Lang} from "@/lib/lang"\n' + source;
	source = replaceRequired(source, "SettingsPanel({t}: { t: Messages })", "SettingsPanel({t, lang, onImported}: {t: Messages, lang: Lang, onImported: (editor: ImportEditor) => void})");
	source = replaceRequired(source, "await PickGameExe()", "await PickGameExe(lang)");
	const index = source.lastIndexOf("</div>");
	if (index < 0) {
		throw new Error("SettingsPanel no longer has a root div.");
	}

	return source.slice(0, index) + "<ImportSettings lang={lang} onImported={onImported} />\n" + source.slice(index);
}

function patchSkillboardPanel(source) {
	source = replaceRequired(source, 'import type { Lang } from "@/lib/lang";',
		'import type { Lang } from "@/lib/lang";\nimport { messages } from "@/lib/messages";\nimport { loadCatalog, masteryRankLabel, useLocaleCatalog } from "@/lib/Locale";');
	source = replaceRequired(source, "    LoadSkillboard,\n    LoadSkillboardCharacters,\n", "");
	source = replaceRequired(source, "    const [text, setText] = useState<Text | null>(null)",
		'    const text = useLocaleCatalog<Text>("skillboardservice.LoadSkillboard", lang)\n    const [saveError, setSaveError] = useState("")');
	source = replaceRequired(source, "        SaveSkillboardEdits([...next].map(([key, v]) => ({ key, values: v }))).catch(() => {})",
		'        setSaveError("")\n        SaveSkillboardEdits([...next].map(([key, v]) => ({ key, values: v }))).catch(error => setSaveError(String(error)))');
	source = replaceRequired(source, '<div className="flex h-full min-h-0 flex-col page-padding">',
		'<div className="flex h-full min-h-0 flex-col page-padding">\n            {saveError && <p role="alert" className="text-destructive">{messages[lang].writeFailed} {saveError}</p>}');
	source = replaceRequired(source, "            LoadSkillboardCharacters() as Promise<Skeleton | null>,\n            LoadSkillboard(lang) as Promise<Text | null>,",
		'            loadCatalog<Skeleton | null>("skillboardservice.LoadSkillboardCharacters"),');
	source = replaceRequired(source, "]).then(([loaded, loadedText, loadedEdits]) => {", "]).then(([loaded, loadedEdits]) => {");
	source = replaceRequired(source, "            setText(loadedText)\n", "");
	source = replaceRequired(source, "        return () => { alive = false }\n    }, [lang])", "        return () => { alive = false }\n    }, [])");
	return replaceRequired(source, 'tier: skill.label,', 'tier: masteryRankLabel(skill.key, skill.label, lang),');
}

function patchStyleSources(source) {
	return replaceRequired(source, '@import "tailwindcss";',
		'@import "tailwindcss" source(none);\n@source ".";\n@source "../index.html";') +
		'\n.sigil-toolbar { display: flex; flex-wrap: wrap; align-items: center; gap: 6px 12px; }\n' +
		'.sigil-toolbar > [data-slot="tabs-list"] { max-width: 100%; flex: none; justify-content: flex-start; overflow-x: auto; overflow-y: hidden; }\n' +
		'.sigil-toolbar [data-slot="tabs-trigger"] { flex: none; }\n' +
		'.sigil-toolbar > :last-child { margin-inline-start: auto; flex: none; }\n';
}

function patchSupportEffectEditor(source) {
	source = replaceRequired(source, 'import type { Lang } from "@/lib/lang";',
		'import type { Lang } from "@/lib/lang";\nimport { useLocaleCatalog } from "@/lib/Locale";');
	const anchor = '    lang: Lang;';
	const next = source.indexOf('}) {', source.indexOf(anchor));
	if (!source.includes(anchor) || next === -1) {
		throw new Error("Upstream support effects props changed.");
	}

	source = source.slice(0, next + 4) + '\n\tconst fieldNames = useLocaleCatalog<Record<string, string>>("actionsservice.LoadBuffLabels", lang);' + source.slice(next + 4);
	return replaceRequired(source, 'label={info.labels[slot] ?? ""}', 'label={fieldNames?.[info.labels[slot]] ?? info.labels[slot] ?? ""}');
}

function replaceRequired(source, original, replacement) {
	if (!source.includes(original)) {
		throw new Error("Upstream declaration changed: " + original);
	}

	return source.replace(original, replacement);
}

function replaceRange(source, first, next, replacement) {
	const start = source.indexOf(first);
	const end = source.indexOf(next, start + first.length);
	if (start === -1 || end === -1) {
		throw new Error("Upstream range changed near: " + first);
	}

	return source.slice(0, start) + replacement + source.slice(end);
}

function writeText(file, content) {
	writeBuildFile(file, content.trimEnd().replace(/\r?\n/g, "\r\n") + "\r\n");
}
