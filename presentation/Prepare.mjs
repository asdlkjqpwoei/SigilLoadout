import { copyFile, cp, mkdir, readFile, readdir, writeFile } from "node:fs/promises";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const [upstream, assets, assetOutput, frontend, codec] = process.argv.slice(2);
const integration = dirname(fileURLToPath(import.meta.url));
const endpoints = {
	actionsservice: "ActionIDs Deploy DeployMissingTracks ListCharacters ListFsm ListGlobalParams ListHiddenMotions ListTracks LoadBuffs LoadCharacterActions LoadFlags LoadFlagsOriginal LoadFsm LoadGlobalParam LoadParamLabels LoadStatusCatalog LoadTrack LoadTrackOriginal Path SaveActions SaveFlags SaveGlobalParam SaveTracks SetActionIDs SetCharacter",
	editservice: "LoadEdits SaveEdits SkillMap SkillTable",
	gameservice: "DetectGameDirAuto GameDirInfo MotInfo MotScale PickGameExe ScaleMotRootMotion SetGameDir",
	limitbonusservice: "Characters LoadLimitBonus LoadLimitBonusCharacters LoadLimitBonusEdits SaveLimitBonusEdits",
	loadoutservice: "CharaNames GemNames LoadConfig LoadExclusives LoadSigils SaveLoadout",
	shellservice: "MinimiseApp SetTrayExitLabel",
	skillboardservice: "LoadSkillboard LoadSkillboardCharacters LoadSkillboardEdits SaveSkillboardEdits",
	extras: "ImportTable ImportSummary ChooseHotkey GetHotkey LoadExtraMasteries LoadMasteryRules LoadNativeMasteries SaveExtraMasteries",
};

await prepareAssets();
await preparePresentation();
await prepareCodec();

async function prepareAssets() {
	await mkdir(assetOutput, { recursive: true });
	await copyFile(join(integration, "MasteryRules.yaml"), join(assetOutput, "mastery_rules.yaml"));
	const characters = JSON.parse(await readFile(join(assets, "chara.json"), "utf8"));
	for (const name of await readdir(assets)) {
		if (name.endsWith(".json")) {
			const data = JSON.parse(await readFile(join(assets, name), "utf8"));
			nameCaptains(name, data, characters);
			await writeText(join(assetOutput, name.replace(/\.json$/, ".yaml")), escapeAscii(JSON.stringify(data)));
		}

		if (name === "data.zip") {
			await copyFile(join(assets, name), join(assetOutput, name));
		}
	}
}

async function preparePresentation() {
	const source = join(upstream, "frontend");
	await mkdir(frontend, { recursive: true });
	for (const name of ["index.html", "package.json", "pnpm-lock.yaml", "pnpm-workspace.yaml", "src"]) {
		await cp(join(source, name), join(frontend, name), { recursive: true, filter: includePresentationFile });
	}

	await copyFile(join(integration, "vite.config.ts"), join(frontend, "vite.config.ts"));
	await copyFile(join(integration, "Extras.tsx"), join(frontend, "src", "components", "Extras.tsx"));
	const bindings = join(frontend, "bindings", "sigilloadout", "service");
	await mkdir(bindings, { recursive: true });
	await copyFile(join(integration, "Bridge.ts"), join(frontend, "bindings", "Bridge.ts"));
	await copyFile(join(integration, "Models.ts"), join(bindings, "models.ts"));

	for (const [service, methods] of Object.entries(endpoints)) {
		const lines = ['import { call } from "../../Bridge";'];
		for (const name of methods.split(" ")) {
			lines.push("", "export function " + name + "(...args: unknown[]): Promise<any> {",
				'\treturn call("' + service + "." + name + '", args);', "}");
		}

		await writeText(join(bindings, service + ".ts"), lines.join("\n"));
	}

	await editText(join(frontend, "src", "App.tsx"), patchApp);
	await editText(join(frontend, "src", "components", "SettingsPanel.tsx"), patchSettings);
	await editText(join(frontend, "src", "lib", "limitbonus.ts"), patchCaptainLists);
}

async function prepareCodec() {
	await mkdir(codec, { recursive: true });
	for (const name of ["go.mod", "go.sum", "appfiles", "service"]) {
		await cp(join(upstream, name), join(codec, name), { recursive: true, filter: includeCodecFile });
	}

	await copyFile(join(integration, "ActionCodec.go"), join(codec, "main.go"));
	await copyFile(join(integration, "ActionImports.go"), join(codec, "service", "action_imports.go"));
	await editText(join(codec, "service", "mot.go"), patchMot);
	await editText(join(codec, "service", "assets.go"), patchAssets);
	await editText(join(codec, "appfiles", "paths.go"), patchUserDirectory);
	for (const file of ["actionconfig", "actionedits", "actiontrackedits", "gamedir", "globalparamedits"]) {
		await editText(join(codec, "service", file + ".go"), patchActionFile);
	}

	await editText(join(codec, "appfiles", "atomicwrite.go"), patchActionWrites);
	await editText(join(codec, "appfiles", "debouncedwrite.go"), patchDebouncer);
	await copyFile(join(integration, "ActionState.go"), join(codec, "appfiles", "state_yaml.go"));
}

function escapeAscii(text) {
	return text.replace(/[^\x00-\x7f]/g, unicodeEscape);
}

function nameCaptains(name, data, characters) {
	if (name === "chara.lang.json") {
		const names = {
			en: ["Gran", "Djeeta"],
			ja: ["\u30b0\u30e9\u30f3", "\u30b8\u30fc\u30bf"],
			ko: ["\uadf8\ub791", "\uc9c0\ud0c0"],
			zh: ["\u53e4\u5170", "\u59ec\u5854"],
		};
		for (const [language, [gran, djeeta]] of Object.entries(names)) {
			data[language].PL0000 = gran;
			data[language].PL0100 = djeeta;
		}
	}

	if (name === "sigils.chara.json") {
		const djeetaHash = characters.PL0100.hash;
		for (const character of data) {
			if (character.hash === djeetaHash) {
				character.player = "PL0100";
			}
		}
	}
}

function includeCodecFile(path) {
	return !/(?:_test\.go|testdata|shellservice\.go)$/.test(path);
}

function includePresentationFile(path) {
	return !/\.test\.tsx?$|[/\\](?:testkit\.tsx|test-setup\.ts)$/.test(path);
}

async function editText(file, transform) {
	const before = (await readFile(file, "utf8")).replace(/\r\n/g, "\n");
	await writeText(file, transform(before));
}

function patchActionFile(source) {
	return source.replace(/"([a-z_]+)\.json"/g, actionYamlName)
		.replace(/os\.ReadFile\((\w+(?:Config|Edits)Path\(\))\)/g, "appfiles.ReadState($1)");
}

function actionYamlName(match, stem) {
	return '"' + stem + '.yaml"';
}

function patchActionWrites(source) {
	const anchor = "func WriteAtomic(path string, data []byte) error {";
	return replaceRequired(source, anchor, anchor + "\n\tdata = EncodeStateASCII(path, data)");
}

function patchApp(source) {
	source = replaceRequired(source, 'import {SettingsPanel}', 'import {ExtraMasteries, masteryLabel, type ImportEditor} from "@/components/Extras"\nimport {SettingsPanel}');
	source = replaceRequired(source, 'useState<TabKey>("general")',
		`useState<TabKey>("general")
	const [editorRevision, setEditorRevision] = useState<Partial<Record<ImportEditor, number>>>({})

	function refreshEditor(editor: ImportEditor) {
		setEditorRevision(nextRevision)

		function nextRevision(revisions: Partial<Record<ImportEditor, number>>) {
			return { ...revisions, [editor]: (revisions[editor] ?? 0) + 1 }
		}
	}`);
	source = replaceRequired(source, '<ActionsPanel t={t}', '<ActionsPanel key={editorRevision.actions} t={t}');
	source = replaceRequired(source, '<LimitBonusEditorPanel lang={lang}', '<LimitBonusEditorPanel key={editorRevision.limitBonus} lang={lang}');
	source = replaceRequired(source, '<SigilEditorPanel lang={lang}', '<SigilEditorPanel key={editorRevision.sigilEditor} lang={lang}');
	source = replaceRequired(source, '<SkillboardPanel lang={lang}', '<SkillboardPanel key={editorRevision.skillboard} lang={lang}');
	source = replaceRequired(source, '"actions" | "settings"', '"actions" | "extraMasteries" | "settings"');
	source = replaceRequired(source, '<TabsTrigger value="settings">', '<TabsTrigger value="extraMasteries">{masteryLabel(lang)}</TabsTrigger>\n\t\t\t\t\t\t\t<TabsTrigger value="settings">');
	source = replaceRequired(source, '<TabsContent value="settings"', '<TabsContent value="extraMasteries" keepMounted className="min-h-0 flex-1 overflow-auto">\n\t\t\t\t\t<ExtraMasteries active={tab === "extraMasteries"} lang={lang} charaNames={charaNames} charaTable={charaTable} />\n\t\t\t\t</TabsContent>\n\t\t\t\t<TabsContent value="settings"');
	return replaceRequired(source, '<SettingsPanel t={t} />', '<SettingsPanel t={t} lang={lang} onImported={refreshEditor} />');
}

function patchAssets(source) {
	source = replaceRequired(source, '"path/filepath"', '"path/filepath"\n\t"strings"');
	source = replaceRequired(source, "filepath.Join(dir, name)",
		'filepath.Join(dir, strings.TrimSuffix(name, ".json") + ".yaml")');
	return replaceRequired(source, 'filepath.Join(dir, "chara.json")', 'filepath.Join(dir, "chara.yaml")');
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

function patchDebouncer(source) {
	source = replaceRequired(source, '\t"github.com/wailsapp/wails/v3/pkg/application"\n', "");
	return source.replace(/\n\t\tif app := application.Get\(\); app != nil \{[^}]+\}/, "");
}

function patchMot(source) {
	source = replaceRequired(source, '\t"github.com/wailsapp/wails/v3/pkg/application"\n', "");
	return source.replace(/\/\/ PickGameExe[^\n]*\nfunc \(s \*GameService\) PickGameExe\(\)[\s\S]*?\n}\n/, "");
}

function patchSettings(source) {
	source = 'import {ImportSettings, type ImportEditor} from "@/components/Extras"\nimport type {Lang} from "@/lib/lang"\n' + source;
	source = replaceRequired(source, "SettingsPanel({t}: { t: Messages })", "SettingsPanel({t, lang, onImported}: {t: Messages, lang: Lang, onImported: (editor: ImportEditor) => void})");
	const index = source.lastIndexOf("</div>");
	if (index < 0) {
		throw new Error("SettingsPanel no longer has a root div.");
	}

	return source.slice(0, index) + "<ImportSettings lang={lang} onImported={onImported} />\n" + source.slice(index);
}


function patchUserDirectory(source) {
	source = replaceRequired(source, 'const UserDirName = "GBFRSigilLoadout"', 'const UserDirName = "GBFRSigilLoadoutWinUI"');
	const anchor = "func UserDir() string {";
	return replaceRequired(source, anchor, anchor + '\n\tif override := os.Getenv("GBFR_SIGIL_DATA_DIR"); filepath.IsAbs(override) {\n\t\treturn override\n\t}');
}

function replaceRequired(source, original, replacement) {
	if (!source.includes(original)) {
		throw new Error("Upstream declaration changed: " + original);
	}

	return source.replace(original, replacement);
}

async function writeText(file, content) {
	await writeFile(file, content.trimEnd().replace(/\r?\n/g, "\r\n") + "\r\n");
}

function unicodeEscape(character) {
	return "\\u" + character.charCodeAt(0).toString(16).padStart(4, "0");
}
