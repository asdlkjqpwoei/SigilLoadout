// Run with Node 22.18+ using node --test src/Test/Bridge.test.mjs.
import assert from "node:assert/strict";
import test from "node:test";

const timers = new Map();
let nextTimer = 0;
let pagehide;
let receive;
let post;
globalThis.window = {
	chrome: { webview: {
		addEventListener(name, listener) {
			assert.equal(name, "message");
			receive = data => listener({ data });
		},
		postMessage(message) {
			post(message);
		},
	} },
	addEventListener(name, listener) {
		assert.equal(name, "pagehide");
		pagehide = listener;
	},
	setTimeout(callback, delay, ...args) {
		timers.set(++nextTimer, { delay, fire: () => callback(...args) });
		return nextTimer;
	},
	clearTimeout(timer) {
		timers.delete(timer);
	},
};

const { call, Events } = await import("../../presentation/Bridge.ts");

test("successful and failed replies clear their timers, including synchronous replies", async () => {
	post = message => {
		assert.equal(Object.keys(message)[0], "id");
		receive({ id: message.id, data: 42 });
	};
	assert.equal(await call("read", []), 42);
	post = ({ id }) => receive({ id, error: "Desktop command is too large." });
	await assert.rejects(call("save", []), /too large/);
	assert.equal(timers.size, 0);
});

test("repeated send failures and timeouts release request capacity", async () => {
	post = () => { throw new Error("send failed"); };
	for (let index = 0; index < 1000; ++index) {
		await assert.rejects(call("save", []), /send failed/);
	}
	assert.equal(timers.size, 0);

	let lastId;
	post = ({ id }) => { lastId = id; };
	for (let index = 0; index < 1000; ++index) {
		const pending = call("read", []);
		receive({ id: null, error: "unmatched" });
		assert.equal(timers.size, 1);
		timers.get(nextTimer).fire();
		await assert.rejects(pending, /Timed out/);
	}
	const expired = lastId;
	const fresh = call("read", []);
	receive({ id: expired, data: "stale" });
	receive({ id: lastId, data: "new" });
	assert.equal(await fresh, "new");
	assert.equal(timers.size, 0);
});

test("full queues reject new work and page closure releases every outstanding request", async () => {
	let sent = 0;
	post = () => { ++sent; };
	const reads = Array.from({ length: 127 }, () => call("read", []));
	const delay = timers.get(nextTimer).delay;
	const picker = call("extras.ImportTable", []);
	assert.ok(timers.get(nextTimer).delay > delay);
	await assert.rejects(call("save", []), /Too many/);
	assert.equal(sent, 128);
	pagehide();
	await Promise.all([...reads, picker].map(request => assert.rejects(request, /closed/)));
	assert.equal(timers.size, 0);
	post = ({ id }) => receive({ id, data: 1 });
	assert.equal(await call("read", []), 1);
});

test("event unsubscription does not disturb a new listener", () => {
	let calls = 0;
	const remove = Events.On("test", () => { ++calls; });
	remove();
	const again = Events.On("test", () => { ++calls; });
	remove();
	receive({ event: "test" });
	again();
	receive({ event: "test" });
	assert.equal(calls, 1);
});
