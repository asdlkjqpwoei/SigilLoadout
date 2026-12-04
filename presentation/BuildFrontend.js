const packageFiles = new Map();
const packageManifests = new Map();
const buildModules = new Map();
const uiRoot = build.workspace;
const uiSource = join(uiRoot, "src");
const outputAssets = join(build.output, "assets");
const browserConditions = ["browser", "import", "default", "require"];
let lucideEntry;
let lucideNames;

async function buildFrontend() {
	preparePresentation(uiRoot);
	lucideEntry = resolvePackage("lucide-react", browserConditions);
	lucideNames = readIconImports();
	const bundle = await rollup.rollup({
		input: join(uiSource, "main.tsx"),
		preserveEntrySignatures: false,
		plugins: [{ name: "sigil-source", resolveId: resolveModule, load: loadModule }],
		onwarn: bundleWarning,
	});
	const result = await bundle.generate({
		format: "es",
		compact: true,
		entryFileNames: "assets/index-[hash].js",
		chunkFileNames: "assets/[name]-[hash].js",
	});
	await bundle.close();

	let entry;
	for (const chunk of result.output) {
		if (chunk.type !== "chunk") {
			throw new Error("Unexpected frontend output " + chunk.fileName);
		}
		const optimized = await Terser.minify(chunk.code, {
			module: true,
			compress: false,
			format: { comments: "some" },
		});
		if (!optimized.code) {
			throw new Error("Cannot optimize frontend chunk " + chunk.fileName);
		}
		writeText(join(build.output, chunk.fileName), optimized.code);
		if (chunk.isEntry) {
			entry = chunk.fileName;
		}
	}
	if (!entry) {
		throw new Error("The frontend bundle has no entry module.");
	}

	await buildStyles();
	let html = readBuildFile(join(uiRoot, "index.html"));
	html = replaceRequired(html, 'src="/src/main.tsx"', 'src="./' + entry + '"');
	html = replaceRequired(html, "</head>", '\t<link rel="stylesheet" href="./assets/index.css" />\n\t</head>');
	writeText(join(build.output, "index.html"), html);
}

async function buildStyles() {
	const stylesheet = join(uiSource, "style.css");
	const tailwind = loadBuildLibrary(resolvePackage("tailwindcss", ["require", "default"]));
	const compiler = await tailwind.compile(readBuildFile(stylesheet), { base: uiSource, loadStylesheet: readStylesheet });
	const candidates = new Set();
	addCandidates(readBuildFile(join(uiRoot, "index.html")), candidates);
	for (const file of listBuildFiles(uiSource)) {
		if (includePresentationFile(file) && /\.(?:ts|tsx|js|jsx|html)$/.test(file)) {
			const text = readBuildFile(file);
			addCandidates(text, candidates);
			if (/\.[jt]sx?$/.test(file)) {
				addLiteralCandidates(file, text, candidates);
			}
		}
	}

	const css = compiler.build(Array.from(candidates).sort()) + "\n" + readBuildFile(join(uiSource, "base.css"));
	writeText(join(outputAssets, "index.css"), css);
}

function addCandidates(text, candidates) {
	// Retain variant separators and arbitrary values for the Tailwind parser.
	for (const match of text.matchAll(/[^\s"'<>\x60{}]+/g)) {
		const token = match[0];
		candidates.add(token);
		candidates.add(token.replace(/^[(),;=]+|[(),;=]+$/g, ""));
	}
	candidates.delete("");
}

function addLiteralCandidates(file, text, candidates) {
	ts.forEachChild(ts.createSourceFile(file, text, ts.ScriptTarget.Latest, false), visit);

	function visit(node) {
		if (ts.isStringLiteralLike(node) || ts.isTemplateLiteralToken(node)) {
			for (const token of node.text.split(/\s+/)) {
				if (token.includes("[") && token.includes("]")) {
					candidates.add(token);
				}
			}
		}
		ts.forEachChild(node, visit);
	}
}

function readStylesheet(specifier, base) {
	const path = specifier.startsWith(".")
		? resolveFile(join(base, specifier))
		: resolvePackage(specifier, ["style", "default", "import"]);
	if (!path) {
		throw new Error("Cannot find stylesheet " + specifier + " from " + base);
	}
	const directory = dirname(path);
	const content = readBuildFile(path).replace(/url\((['"]?)(\.\/[^)'"]+)\1\)/g, rewrite);
	return { content, base: directory, path };

	function rewrite(_expression, _quote, relative) {
		const input = join(directory, relative);
		const name = input.slice(input.lastIndexOf("/") + 1);
		copyBuildFile(input, join(outputAssets, "fonts", name));
		return 'url("./fonts/' + name + '")';
	}
}

function loadBuildLibrary(path) {
	const existing = buildModules.get(path);
	if (existing) {
		return existing.exports;
	}

	const module = { exports: {} };
	buildModules.set(path, module);
	const initialize = new Function("exports", "module", "require", readBuildFile(path));
	initialize(module.exports, module, requireLibrary);
	return module.exports;

	function requireLibrary(specifier) {
		const dependency = specifier.startsWith(".")
			? resolveFile(join(dirname(path), specifier))
			: resolvePackage(specifier, ["require", "default"]);
		if (!dependency) {
			throw new Error("Cannot load " + specifier + " from " + path);
		}
		return loadBuildLibrary(dependency);
	}
}

function loadModule(path) {
	if (path.endsWith(".css")) {
		return "export {};";
	}
	const source = readBuildFile(path);
	if (path.endsWith(".json")) {
		return "export default " + JSON.stringify(JSON.parse(source)) + ";";
	}
	if (path.startsWith(uiRoot + "/")) {
		return ts.transpileModule(source, {
			fileName: path,
			compilerOptions: {
				target: ts.ScriptTarget.ES2020,
				module: ts.ModuleKind.ESNext,
				jsx: ts.JsxEmit.ReactJSX,
				removeComments: true,
			},
		}).outputText;
	}

	const code = source.replaceAll("process.env.NODE_ENV", '"production"');
	if (path === lucideEntry && lucideNames.size > 0) {
		return keepIconExports(path, code);
	}
	if (path.endsWith(".mjs") || !/\b(?:exports|require)\b/.test(code)) {
		return code;
	}
	const tree = ts.createSourceFile(path, code, ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
	return ts.isExternalModule(tree) ? code : wrapCommonJs(tree, code);
}

function readIconImports() {
	const result = new Set();
	for (const path of listBuildFiles(uiSource)) {
		if (!/\.[jt]sx?$/.test(path) || !includePresentationFile(path)) {
			continue;
		}
		const source = readBuildFile(path);
		if (!source.includes("lucide-react")) {
			continue;
		}
		const tree = ts.createSourceFile(path, source, ts.ScriptTarget.Latest, true);
		for (const statement of tree.statements) {
			if (!ts.isImportDeclaration(statement) || statement.moduleSpecifier.text !== "lucide-react") {
				continue;
			}
			const bindings = statement.importClause?.namedBindings;
			if (!bindings || !ts.isNamedImports(bindings) || statement.importClause.name) {
				return new Set();
			}
			for (const entry of bindings.elements) {
				result.add((entry.propertyName || entry.name).text);
			}
		}
	}
	return result;
}

function keepIconExports(path, source) {
	const tree = ts.createSourceFile(path, source, ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
	const pending = new Set(lucideNames);
	const selected = [];
	for (const statement of tree.statements) {
		if (!ts.isExportDeclaration(statement) || !statement.moduleSpecifier ||
			!statement.exportClause || !ts.isNamedExports(statement.exportClause)) {
			continue;
		}
		let used = false;
		for (const entry of statement.exportClause.elements) {
			used = pending.delete(entry.name.text) || used;
		}
		if (used) {
			selected.push(statement.getText(tree));
		}
	}
	return pending.size ? source : selected.join("\n");
}

function wrapCommonJs(tree, code) {
	const production = code.match(/module\.exports\s*=\s*require\(["']([^"']+\.production(?:\.min)?\.js)["']\)/);
	if (production && code.length < 1600) {
		const entry = JSON.stringify(production[1]);
		return "export { default } from " + entry + ";\nexport * from " + entry + ";";
	}

	const required = new Map();
	const names = new Set();
	let forwarded;
	visit(tree);
	const lines = [];
	for (const [id, index] of required) {
		lines.push("import * as input" + index + " from " + JSON.stringify(id) + ";");
	}
	lines.push("const module = { exports: {} };", "const imported = Object.create(null);");
	for (const [id, index] of required) {
		lines.push("imported[" + JSON.stringify(id) + "] = input" + index + ";");
	}
	lines.push(
		"function require(id) {",
		"	const source = imported[id];",
		'	if (!source) { throw new Error("Unresolved CommonJS dependency " + id); }',
		"	return 'default' in source ? source.default : source;",
		"}",
		"(function(exports, require, module) {",
		code,
		"})(module.exports, require, module);",
		"export default module.exports;",
	);
	let index = 0;
	for (const name of names) {
		if (name !== "default" && name !== "__esModule") {
			lines.push("const named" + index + " = module.exports[" + JSON.stringify(name) + "];",
				"export { named" + index + " as " + name + " };");
			++index;
		}
	}
	if (forwarded && names.size === 0) {
		lines.push("export * from " + JSON.stringify(forwarded) + ";");
	}
	return lines.join("\n");

	function visit(node) {
		const dependency = requiredName(node);
		if (dependency && !required.has(dependency)) {
			required.set(dependency, required.size);
		}
		if (ts.isBinaryExpression(node) && node.operatorToken.kind === ts.SyntaxKind.EqualsToken) {
			const target = node.left.getText(tree);
			const match = target.match(/^(?:module\.)?exports\.([a-zA-Z_$][\w$]*)$/);
			if (match) {
				names.add(match[1]);
			} else if (target === "module.exports") {
				forwarded = requiredName(node.right);
				if (ts.isObjectLiteralExpression(node.right)) {
					for (const property of node.right.properties) {
						if (property.name && ts.isIdentifier(property.name)) {
							names.add(property.name.text);
						}
					}
				}
			}
		}
		ts.forEachChild(node, visit);
	}
}

function requiredName(node) {
	if (ts.isCallExpression(node) && ts.isIdentifier(node.expression) && node.expression.text === "require" &&
		node.arguments.length === 1 && ts.isStringLiteralLike(node.arguments[0])) {
		return node.arguments[0].text;
	}
}

function resolveModule(specifier, importer) {
	if (specifier === "@wailsio/runtime") {
		return join(uiRoot, "bindings", "Bridge.ts");
	}
	let path;
	if (specifier.startsWith("@/")) {
		path = resolveFile(join(uiSource, specifier.slice(2)));
	} else if (specifier.startsWith(".")) {
		path = resolveFile(join(dirname(importer), specifier));
	} else if (/^(?:[a-zA-Z]:\/|\/)/.test(specifier)) {
		path = resolveFile(specifier);
	} else if (specifier.startsWith("#")) {
		path = resolvePrivateImport(specifier, importer);
	} else {
		path = resolvePackage(specifier, browserConditions);
	}
	if (!path) {
		throw new Error("Cannot resolve " + specifier + " from " + (importer || "the frontend entry"));
	}
	return path;
}

function resolvePackage(specifier, conditions) {
	const parts = specifier.split("/");
	const length = specifier.startsWith("@") ? 2 : 1;
	const name = parts.slice(0, length).join("/");
	const subpath = parts.slice(length).join("/");
	const relative = build.index[name];
	if (!relative) {
		throw new Error("Missing locked frontend package " + name);
	}
	const root = join(build.packages, relative);
	const manifest = readManifest(root);
	const target = packageExport(manifest.exports, subpath ? "./" + subpath : ".", conditions);
	if (target) {
		return resolveFile(join(root, target));
	}
	if (subpath) {
		return resolveFile(join(root, subpath));
	}
	if (conditions[0] === "style") {
		return resolveFile(join(root, manifest.style || "index.css"));
	}
	return resolveFile(join(root, manifest.module || manifest.main || "index.js"));
}

function readManifest(root) {
	if (!packageManifests.has(root)) {
		packageManifests.set(root, JSON.parse(readBuildFile(join(root, "package.json"))));
	}
	return packageManifests.get(root);
}

function resolvePrivateImport(specifier, importer) {
	for (const relative of Object.values(build.index)) {
		const root = join(build.packages, relative);
		if (importer.startsWith(root + "/")) {
			const target = packageExport(readManifest(root).imports, specifier, browserConditions);
			if (target) {
				return target.startsWith(".") ? resolveFile(join(root, target)) : resolvePackage(target, browserConditions);
			}
		}
	}
	return null;
}

function packageExport(exports, key, conditions) {
	if (!exports || typeof exports !== "object" || Array.isArray(exports)) {
		return key === "." ? chooseExport(exports, conditions) : null;
	}
	if (Object.hasOwn(exports, key)) {
		return chooseExport(exports[key], conditions);
	}
	for (const pattern of Object.keys(exports)) {
		const i = pattern.indexOf("*");
		if (i < 0) {
			continue;
		}
		const prefix = pattern.slice(0, i);
		const suffix = pattern.slice(i + 1);
		if (key.startsWith(prefix) && key.endsWith(suffix)) {
			const target = chooseExport(exports[pattern], conditions);
			if (target) {
				return target.replaceAll("*", key.slice(prefix.length, key.length - suffix.length));
			}
		}
	}
	return key === "." ? chooseExport(exports, conditions) : null;
}

function chooseExport(value, conditions) {
	if (!value) {
		return null;
	}
	if (typeof value === "string") {
		return value;
	}
	if (Array.isArray(value)) {
		for (const entry of value) {
			const target = chooseExport(entry, conditions);
			if (target) {
				return target;
			}
		}
		return null;
	}
	for (const name of conditions) {
		const target = chooseExport(value[name], conditions);
		if (target) {
			return target;
		}
	}
	return null;
}

function resolveFile(path) {
	if (packageFiles.has(path)) {
		return packageFiles.get(path);
	}
	for (const suffix of ["", ".ts", ".tsx", ".js", ".mjs", ".cjs", "/index.ts", "/index.tsx", "/index.js"]) {
		const candidate = path + suffix;
		if (buildFileExists(candidate)) {
			packageFiles.set(path, candidate);
			return candidate;
		}
	}
	packageFiles.set(path, null);
	return null;
}

function bundleWarning(warning) {
	if (warning.code !== "MODULE_LEVEL_DIRECTIVE" && warning.code !== "CIRCULAR_DEPENDENCY" && warning.code !== "INVALID_ANNOTATION") {
		reportBuildWarning(warning.message);
	}
}

function dirname(path) {
	return path.slice(0, path.lastIndexOf("/"));
}
