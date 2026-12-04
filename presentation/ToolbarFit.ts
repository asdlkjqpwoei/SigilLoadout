import { useLayoutEffect, type RefObject } from "react";
import { call } from "../bindings/Bridge";
import type { Lang } from "@/lib/lang";

export function useToolbarFit(toolbar: RefObject<HTMLDivElement | null>, language: Lang) {
	useLayoutEffect(observeToolbar, [language, toolbar]);

	function observeToolbar() {
		document.documentElement.lang = language;
		const bar = toolbar.current;
		const tabs = bar?.firstElementChild;
		const languages = bar?.lastElementChild;
		if (!bar || !tabs || !languages) {
			return;
		}

		let active = true;
		let frame = 0;
		let previousWidth = 0;
		let previousViewport = 0;
		const observer = new ResizeObserver(schedule);
		observer.observe(bar);
		observer.observe(tabs);
		observer.observe(languages);
		window.addEventListener("resize", schedule);
		void document.fonts.ready.then(schedule);
		measure();
		return stop;

		function schedule() {
			if (active && !frame) {
				frame = requestAnimationFrame(measure);
			}
		}

		function measure() {
			frame = 0;
			if (!bar || !tabs || !languages) {
				return;
			}

			const viewport = document.documentElement.clientWidth;
			if (!viewport) {
				return;
			}

			const margin = Math.max(0, viewport - bar.getBoundingClientRect().width);
			const gap = pixels(getComputedStyle(bar).columnGap);
			const width = Math.ceil(intrinsicWidth(tabs) + intrinsicWidth(languages) + margin + gap + 2);
			if (width !== previousWidth || viewport !== previousViewport) {
				previousWidth = width;
				previousViewport = viewport;
				void call("shellservice.FitToolbar", [width, viewport]).catch(report);
			}
		}

		function report(error: unknown) {
			if (active) {
				console.error(error);
			}
		}

		function stop() {
			active = false;
			cancelAnimationFrame(frame);
			observer.disconnect();
			window.removeEventListener("resize", schedule);
		}
	}
}

function intrinsicWidth(element: Element): number {
	return Math.max(element.getBoundingClientRect().width, element.scrollWidth);
}

function pixels(value: string): number {
	return Number.parseFloat(value) || 0;
}
