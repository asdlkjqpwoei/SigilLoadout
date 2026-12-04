import { call } from "../bindings/Bridge";
import type { CharaTable } from "@/lib/chara";
import { initialLang, type Lang } from "@/lib/lang";
import { loadCatalog } from "@/lib/Locale";
import {
	configToSlots,
	itemRowsOf,
	padSlots,
	parseExclusiveTable,
	parseSigilRows,
	sanitizeExclusiveState,
	skillTableOf,
	type Exclusive,
	type ExclusiveState,
	type Sigil,
	type SigilRow,
	type Skill,
	type Slot,
} from "@/lib/model";

export type LoadoutFailure = { kind: "sigil" | "config" | "exclusive" | "save" | "tables"; error?: unknown };
export type LoadoutLabels = { names: Record<string, string>; charas: Record<string, string> };

export type StartupData = {
	charaTable: CharaTable;
	exclusiveState?: ExclusiveState;
	exclusiveTable: Exclusive[];
	failure: LoadoutFailure | null;
	labels: LoadoutLabels;
	lang: Lang;
	loadoutRead: boolean;
	sigils: Sigil[];
	skills: Skill[];
	slots: Slot[];
};

type StartupReply = {
	charaNames?: Record<string, string>;
	charaTable?: CharaTable;
	config?: { exclusive?: unknown; slots?: unknown } | null;
	errors?: { config?: string; exclusives?: string; sigils?: string };
	exclusives?: unknown;
	lang: Lang;
	names?: Record<string, string>;
	sigils?: { sigils?: SigilRow[] };
};

export async function loadStartup(): Promise<StartupData> {
	const lang = initialLang();
	try {
		const reply = await call("startup.Load", [lang]) as StartupReply;
		return prepareLoadout(reply);
	} catch (error) {
		return prepareLoadout({lang, errors: {config: String(error)}});
	}
}

export function prepareEditors(lang: Lang, loadActions: () => Promise<unknown>): () => void {
	let active = true;
	let frame = 0;
	let idle = 0;
	void document.fonts.ready.then(waitForPaint);
	return cancel;

	function waitForPaint() {
		if (active) {
			frame = requestAnimationFrame(afterPaint);
		}
	}

	function afterPaint() {
		frame = requestAnimationFrame(queue);
	}

	function queue() {
		if (window.requestIdleCallback) {
			idle = window.requestIdleCallback(prepare);
		} else {
			frame = requestAnimationFrame(prepare);
		}
	}

	function prepare() {
		void loadActions().catch(report);
		void loadCatalog("skillboardservice.LoadSkillboardCharacters").catch(report);
		void loadCatalog("skillboardservice.LoadSkillboard", lang).catch(report);
		if (lang !== "zh") {
			void loadCatalog("actionsservice.LoadActionNames", lang).catch(report);
		}

		void loadCatalog("actionsservice.LoadParamLabels", lang).catch(report);
		void loadCatalog("actionsservice.LoadStatusCatalog", lang).catch(report);
	}

	function report(error: unknown) {
		console.error(error);
	}

	function cancel() {
		active = false;
		cancelAnimationFrame(frame);
		if (idle) {
			window.cancelIdleCallback(idle);
		}
	}
}

export function presentAfterPaint(): () => void {
	let active = true;
	let frame = 0;
	void document.fonts.ready.then(waitForPaint);
	return cancel;

	function waitForPaint() {
		if (active) {
			frame = requestAnimationFrame(afterPaint);
		}
	}

	function afterPaint() {
		frame = requestAnimationFrame(present);
	}

	function present() {
		void call("startup.Present", []);
	}

	function cancel() {
		active = false;
		cancelAnimationFrame(frame);
	}
}

function prepareLoadout(reply: StartupReply): StartupData {
	let failure: LoadoutFailure | null = null;
	let sigils: Sigil[] = [];
	let skills: Skill[] = [];
	if (reply.errors?.sigils) {
		failure = {kind: "sigil", error: reply.errors.sigils};
	} else if (reply.sigils) {
		try {
			const rows = parseSigilRows(reply.sigils);
			sigils = itemRowsOf(rows);
			skills = skillTableOf(rows);
		} catch (error) {
			failure = {kind: "sigil", error};
		}
	}

	let loadoutRead = false;
	let savedSlots: Slot[] = [];
	let exclusiveState: ExclusiveState | undefined;
	if (reply.errors?.config) {
		failure = {kind: "config", error: reply.errors.config};
	} else if (reply.config) {
		try {
			savedSlots = configToSlots(reply.config, sigils, skills);
			exclusiveState = sanitizeExclusiveState(reply.config.exclusive);
			loadoutRead = true;
		} catch (error) {
			failure = {kind: "config", error};
		}
	}

	let exclusiveTable: Exclusive[] = [];
	if (reply.errors?.exclusives) {
		failure = {kind: "exclusive", error: reply.errors.exclusives};
	} else if (reply.exclusives !== undefined) {
		try {
			exclusiveTable = parseExclusiveTable(reply.exclusives);
		} catch (error) {
			failure = {kind: "exclusive", error};
		}
	}

	return {
		charaTable: reply.charaTable ?? {},
		exclusiveState,
		exclusiveTable,
		failure,
		labels: { names: reply.names ?? {}, charas: reply.charaNames ?? {} },
		lang: reply.lang,
		loadoutRead,
		sigils,
		skills,
		slots: padSlots(savedSlots),
	};
}
