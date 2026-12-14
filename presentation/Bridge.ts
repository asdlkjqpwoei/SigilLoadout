type Reply = { id?: number; data?: unknown; error?: string; event?: string };
type Resolve = (value: unknown) => void;
type Reject = (error: Error) => void;
type Operation = { resolve: Resolve; reject: Reject; timer: number; method: string };
type Listener = (event: { data: unknown }) => void;
type WebView = {
	addEventListener(event: "message", handler: (event: MessageEvent<Reply>) => void): void;
	postMessage(message: unknown): void;
};

const webView = (window as typeof window & { chrome: { webview: WebView } }).chrome.webview;
const pending = new Map<number, Operation>();
const events = new Map<string, Set<Listener>>();
const maxPending = 128;
const commandTimeout = 120_000;
const pickerTimeout = 15 * 60_000;
let next = 0;

webView.addEventListener("message", receive);
window.addEventListener("pagehide", cancelPending);

export const Events = { On: on };

export function call(method: string, args: unknown[]): Promise<unknown> {
	if (pending.size >= maxPending) {
		return Promise.reject(new Error("Too many pending desktop commands. Please try again."));
	}

	const id = ++next;
	return new Promise(send);

	function send(resolve: Resolve, reject: Reject) {
		const picker = method === "gameservice.PickGameExe" || method === "extras.ImportTable";
		const timer = window.setTimeout(expire, picker ? pickerTimeout : commandTimeout, id);
		pending.set(id, { resolve, reject, timer, method });
		try {
			// Keep the ID first so the host can reject oversized messages without parsing their arguments.
			webView.postMessage({ id, method, args });
		} catch (error) {
			take(id);
			throw error;
		}
	}
}

function take(id: number): Operation | undefined {
	const operation = pending.get(id);
	if (operation) {
		pending.delete(id);
		window.clearTimeout(operation.timer);
	}
	return operation;
}

function expire(id: number) {
	const operation = take(id);
	if (operation) {
		operation.reject(new Error("Timed out waiting for " + operation.method + ". The command may still complete."));
	}
}

function cancelPending() {
	for (const id of pending.keys()) {
		take(id)?.reject(new Error("The desktop page was closed."));
	}
}

function on(event: string, listener: Listener): () => void {
	const listeners = events.get(event) ?? new Set<Listener>();
	listeners.add(listener);
	events.set(event, listeners);
	return remove;

	function remove() {
		listeners.delete(listener);
		if (!listeners.size && events.get(event) === listeners) {
			events.delete(event);
		}
	}
}

function receive(message: MessageEvent<Reply>) {
	const reply = message.data;
	if (reply.event) {
		const listeners = events.get(reply.event);
		if (listeners) {
			for (const listener of listeners) {
				listener({ data: reply.data });
			}
		}

		return;
	}

	if (typeof reply.id !== "number") {
		return;
	}

	const operation = take(reply.id);
	if (!operation) {
		return;
	}

	if (reply.error !== undefined) {
		operation.reject(new Error(reply.error));
	} else {
		operation.resolve(reply.data);
	}
}
