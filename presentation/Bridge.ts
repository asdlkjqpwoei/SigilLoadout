type Reply = { id?: number; data?: unknown; error?: string; event?: string };
type Resolve = (value: unknown) => void;
type Reject = (error: Error) => void;
type Listener = (event: { data: unknown }) => void;
type WebView = {
	addEventListener(event: "message", handler: (event: MessageEvent<Reply>) => void): void;
	postMessage(message: unknown): void;
};

const webView = (window as Window & { chrome: { webview: WebView } }).chrome.webview;
const pending = new Map<number, { resolve: Resolve; reject: Reject }>();
const events = new Map<string, Set<Listener>>();
let next = 0;

webView.addEventListener("message", receive);

export const Events = { On: on };

export function call(method: string, args: unknown[]): Promise<unknown> {
	const id = ++next;
	return new Promise(send);

	function send(resolve: Resolve, reject: Reject) {
		pending.set(id, { resolve, reject });
		webView.postMessage({ id, method, args });
	}
}

function on(event: string, listener: Listener): () => void {
	const listeners = events.get(event) ?? new Set<Listener>();
	listeners.add(listener);
	events.set(event, listeners);
	return remove;

	function remove() {
		listeners.delete(listener);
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

	if (reply.id === undefined) {
		return;
	}

	const operation = pending.get(reply.id);
	if (!operation) {
		return;
	}

	pending.delete(reply.id);
	if (reply.error) {
		operation.reject(new Error(reply.error));
	} else {
		operation.resolve(reply.data);
	}
}
