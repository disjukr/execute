import { createEffect, onSettled } from "solid-js";
import type { JSX } from "@solidjs/web";
import { buttonFrame, edge, pushButton, systemColors } from "./windows-theme.js";
import "./shell-button.css";

const span = edge * 2 + 1;
const states = pushButton.states.map((_, i) => buttonFrame(i + 1));

function position(a: number, size: number) {
  const b = size - a - 1;
  if (a >= edge && b >= edge) return edge;
  return a <= b ? a : 2 * edge - b;
}

/** Paint in device pixels. Only the middle of each edge stretches. */
function paint(ctx: CanvasRenderingContext2D, frame: Uint32Array, focus: boolean) {
  const { width, height } = ctx.canvas;
  if (!width || !height) return;
  const image = ctx.createImageData(width, height);
  let index = 0;
  for (let y = 0; y < height; ++y) {
    const row = position(y, height) * span;
    for (let x = 0; x < width; ++x) {
      let pixel = frame[row + position(x, width)];
      if (focus && ((x + y) & 1) &&
          Math.min(x, y, width - x - 1, height - y - 1) === pushButton.content) {
        pixel ^= systemColors.COLOR_BTNFACE;
      }
      image.data[index++] = pixel >>> 16 & 255;
      image.data[index++] = pixel >>> 8 & 255;
      image.data[index++] = pixel & 255;
      image.data[index++] = pixel >>> 24;
    }
  }
  ctx.putImageData(image, 0, 0);
}

export interface ShellButtonProps {
  children: JSX.Element;
  primary?: boolean;
  disabled?: boolean;
  type?: "submit" | "button";
  title?: string;
  label?: string;
  onClick?: (event: MouseEvent) => void;
  ref?: (element: HTMLButtonElement) => void;
}

/** Keep native form, focus, activation and accessibility semantics. */
export function ShellButton(props: ShellButtonProps) {
  let button!: HTMLButtonElement, surface!: HTMLCanvasElement;
  let redraw: (() => void) | undefined;
  createEffect(() => [props.primary, props.disabled], () => redraw?.());
  onSettled(() => {
    const ctx = surface.getContext("2d")!;
    button.style.setProperty("--disabled-label", "#" + pushButton.states[3].text.toString(16).padStart(6, "0"));
    const events = new AbortController();
    const reduced = matchMedia("(prefers-reduced-motion: reduce)");
    let state = 0, hot = false, pressed = false, keyboard = false, frame = 0;
    let pixels = states[0];
    function update() {
      const next = button.disabled ? 4 : keyboard || (pressed && hot) ? 3 : hot ? 2 : props.primary ? 5 : 1;
      const previous = state;
      state = next;
      button.dataset.state = String(state);
      const focus = button.matches(":focus-visible");
      const target = states[state - 1];
      const duration = previous && !reduced.matches ? pushButton.transitions[previous - 1][state - 1] : 0;
      cancelAnimationFrame(frame);
      if (!duration) {
        pixels = target;
        paint(ctx, target, focus);
        return;
      }
      const from = pixels, start = performance.now();
      function tick(time: number) {
        const t = Math.max(0, (time - start) / duration);
        if (t >= 1) {
          pixels = target;
        } else {
          pixels = from.map((color, i) => {
            let value = color & 0xff000000;
            for (const shift of [0, 8, 16]) {
              const a = color >>> shift & 255, b = target[i] >>> shift & 255;
              value |= Math.round(a + (b - a) * t) << shift;
            }
            return value;
          });
          frame = requestAnimationFrame(tick);
        }
        paint(ctx, pixels, focus);
      }
      frame = requestAnimationFrame(tick);
    }
    function listen<K extends keyof HTMLElementEventMap>(name: K, fn: (event: HTMLElementEventMap[K]) => void) {
      button.addEventListener(name, fn, { signal: events.signal });
    }
    listen("pointerenter", event => {
      hot = true;
      pressed = !!(event.buttons & 1) && button.matches(":active");
      update();
    });
    listen("pointerleave", () => { hot = false; update(); });
    listen("pointerdown", event => { if (event.button === 0) { hot = pressed = true; update(); } });
    listen("pointerup", () => { pressed = false; update(); });
    listen("pointercancel", () => { hot = pressed = false; update(); });
    listen("keydown", event => { if (event.key === " " && !event.repeat) { keyboard = true; update(); } });
    listen("keyup", event => { if (event.key === " ") { keyboard = false; update(); } });
    listen("focus", update);
    listen("blur", () => { keyboard = pressed = false; update(); });
    function resize(entry?: ResizeObserverEntry) {
      const rect = entry?.contentRect ?? surface.getBoundingClientRect();
      const size = entry?.devicePixelContentBoxSize?.[0];
      // Some browsers expose the unscaled content box as device pixels
      // under emulation. Keep genuine subpixel edge rounding when available.
      function length(css: number, px?: number) {
        const expected = css * devicePixelRatio;
        return px !== undefined && Math.abs(px - expected) < 1 ? px : Math.round(expected);
      }
      surface.width = length(rect.width, size?.inlineSize);
      surface.height = length(rect.height, size?.blockSize);
      update();
    }
    const observer = new ResizeObserver(([entry]) => resize(entry));
    function watchScale() {
      matchMedia(`(resolution: ${devicePixelRatio}dppx)`).addEventListener("change", () => {
        resize();
        watchScale();
      }, { once: true, signal: events.signal });
    }
    watchScale();
    try {
      observer.observe(surface, { box: "device-pixel-content-box" });
    } catch {
      observer.observe(surface);
    }
    redraw = update;
    update();
    return () => {
      redraw = undefined;
      events.abort();
      observer.disconnect();
      cancelAnimationFrame(frame);
    };
  });
  return <button class="execute-shell-button" ref={el => { button = el; props.ref?.(el); }}
    title={props.title} aria-label={props.label} type={props.type ?? "button"}
    disabled={props.disabled} onClick={e => props.onClick?.(e)}>
    <canvas aria-hidden="true" ref={surface} />
    <span>{props.children}</span>
  </button>;
}
