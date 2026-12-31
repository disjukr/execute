import "./style.css";
import {
  createEffect,
  createMemo,
  createSignal,
  For,
  onCleanup,
  onSettled,
  untrack,
} from "solid-js";
import {
  runExecutable,
  type ExecuteLocale,
  type MenuItem,
  type ShellEvent,
  type SendCommand,
  type SurfaceOpen,
} from "./launch";
import { recentDocumentList, type ExecuteRecentDocument, type RecentDocumentUpdate } from "./recent-documents";
export type { ExecuteRecentDocument } from "./recent-documents";
import { WindowThumbnail } from "./window-thumbnail";
import { executableIcon } from "./executable-icon";
import { createFileShell } from "./shell/host";
import { menuHandlers, menuHostImage, type MenuHost } from "./shell/extensions";
import { ExplorerTask, ShellWindow } from "./shell/window";
import { parent, samePath, type ExecuteFileShell } from "./shell/workspace";
import { IconSource, createIconSource } from "./shell/icons";
export type { ExecuteShellIcons } from "./shell/stock-icons";
export type { ExecuteFileShell } from "./shell/workspace";

import type { JSX } from "@solidjs/web";

import { readBytes, type ExecuteFileSystem } from "./file-system.js";
import { windowsPath } from "./windows-path";
import type { LaunchSpec } from "./launch-spec";
import type { ExecuteDllSearch } from "./dll-search";
export type { DllSearchRequest, ExecuteDllSearch } from "./dll-search";
import type { ExecuteNetwork } from "./network";
import type { ExecuteRegistry } from "./registry";
export type { ExecuteRegistry, RegistryHive, RegistryKey, RegistryKeyInfo, RegistrySubkey, RegistryValue } from "./registry";
export {
  memoryFileSystem,
  type ExecuteFileSystem,
  type ExecuteDirectoryWatchEvent,
  type ExecuteDirectoryWatchOptions,
  type ExecuteFileReveal,
  type ExecuteFileStat,
  type FileContents,
} from "./file-system.js";

export type { ExecuteLocale, ExecutePrinter, PulmuEvent } from "./launch";
export type { GuestFilePickerProvider, GuestFilePickerRequest, GuestFilePickerResult,
  GuestFilePickerEvent, GuestFilePickerNotify } from "./file-picker";

export { readRegisteredPackage } from "./registered-package";
export type { LaunchSpec, ExecuteWindowsPackageData } from "./launch-spec";
export type {
  ExecuteNetwork,
  NetworkAdapter,
  NetworkEndpoint,
  NetworkFamily,
  TcpConnection,
  UdpDatagram,
  UdpSocket,
} from "./network";

export interface DesktopShortcut extends LaunchSpec {
  label?: string;
}
export interface ExecuteDesktopProps {
  printer?: import("./launch").ExecutePrinter;
  /** Public directory containing the runtime assets. Defaults to ./execute-runtime/. */
  assetsURL?: string | URL;
  muted?: boolean;
  /** Pace D3D9 beyond a frame budget in ms. PE32 auto-detects sustained slow rendering. False keeps wall time. */
  d3d9FrameBudgetMs?: number | false;
  /** Enable cost-driven, single-entry CFG optimization. Defaults on with automatic Tier 3. */
  tier2?: boolean;
  /** Select passes per path (default), force page promotion (true), test paths or PE32 loops, or disable Tier 3 (false). */
  tier3?: boolean | "loop" | "paths" | "auto";
  /** Opt in to compiler timings and per-thread instruction counters. */
  onPulmu?: (event: import("./launch").PulmuEvent) => void;
  locale?: ExecuteLocale;
  fileSystem: ExecuteFileSystem;
  /** Overrides the built-in Open/Save UI for this desktop. */
  filePicker?: import("./file-picker").GuestFilePickerProvider;
  /** Explorer and common dialogs use the guest stat/listDirectory provider.
   * Pass false to disable the built-in views while retaining explicit providers. */
  fileShell?: ExecuteFileShell | false;
  /** Optional Windows registry provider for supported x64 guest calls. */
  registry?: ExecuteRegistry;
  /** Non-extractable AES-GCM-256 key for CryptProtectData in this guest
   * profile. Keep it with the virtual filesystem across launches. */
  dataProtectionKey?: CryptoKey;
  /** Optional ordered package candidates for the guest's named DLL loads. */
  dllSearch?: ExecuteDllSearch;
  /** Optional raw v6 .apiset namespace for AMD64 launches; replaces Wine's table. */
  apiSetSchema?: Uint8Array;
  shortcuts: readonly DesktopShortcut[];
  /** Launch once per desktop mount without looking up a shortcut. */
  autoRun?: LaunchSpec | string;
  /** Optional host resolver and outbound TCP and UDP transport for guest Winsock. */
  network?: ExecuteNetwork;
  onShortcutRename?: (path: string, label: string) => void;
  onShortcutRemove?: (path: string) => void;
  /** Observe up to 32 verified local files from this desktop’s guest Shell MRU,
   * newest first. History is not persisted and resets with the filesystem. */
  onRecentDocumentsChange?: (documents: readonly ExecuteRecentDocument[]) => void;
  taskbarStart?: JSX.Element;
  desktopMenuItems?: readonly { label: string; onSelect: () => void }[];
  onOutput?: (chunk: Uint8Array) => void;
  /** Observe the root guest's exit code. Launch errors and aborted runs use no exit callback. */
  /** Resolve untrusted shell URIs to guest apps only. Unhandled by default. */
  openGuestUri?: (uri: string) => boolean | Promise<boolean>;
  onExit?: (code: number) => void;
  onError?: (error: Error) => void;
}

type Point = { x: number; y: number };
type AppIcon = {
  src?: string;
  name: () => string;
};
type Shortcut = AppIcon & {
  path: string;
  spec: LaunchSpec;
  rename: (name: string) => void;
  pos: [number, number];
  element?: HTMLDivElement;
};
type DesktopWindow = SurfaceOpen & {
  group: number;
  send: SendCommand;
  app: string;
  guestHidden: () => boolean;
  setGuestHidden: (value: boolean) => void;
  dwmCloaked: () => boolean;
  setDwmCloaked: (value: boolean) => void;
  taskbarMotion?: Animation;
  snapPreview?: HTMLElement;
  captionURL?: string;
};
type Task = {
  app: string;
  group: number;
  pid: number;
  name: string;
  icon: AppIcon;
};
type ButtonEvent = MouseEvent & { currentTarget: HTMLButtonElement };
type TrayIcon = {
  group: number;
  key: string;
  tip: string;
  icon: AppIcon;
  src?: string;
  invoke: (event: ButtonEvent, context: boolean) => void;
};
type MenuState = Point & {
  items: MenuItem[];
  done?: (id: number) => void;
  owner?: { group: number; tid: number };
  returnFocus?: HTMLElement;
};

function appName(path: string) {
  return path.split(/[\\/]/).at(-1) ?? path;
}

function createAppIcon(src?: string): HTMLSpanElement {
  const icon = document.createElement("span");
  icon.className = "execute-app-icon";
  icon.setAttribute("aria-hidden", "true");
  if (src) {
    const image = document.createElement("img");
    image.src = src;
    image.alt = "";
    icon.append(image);
  } else {
    icon.append(document.createElement("i"));
  }
  return icon;
}

function drag(
  element: HTMLElement,
  down: PointerEvent,
  move: (dx: number, dy: number) => void,
  drop?: (event: PointerEvent) => void,
) {
  if (down.button !== 0) return;
  const { pointerId, clientX, clientY } = down;
  element.setPointerCapture(pointerId);
  function motion(e: PointerEvent) {
    if (e.pointerId === pointerId)
      move(e.clientX - clientX, e.clientY - clientY);
  }
  function end(e: PointerEvent) {
    if (e.pointerId !== pointerId) return;
    element.removeEventListener("pointerup", release);
    element.removeEventListener("pointermove", motion);
    element.removeEventListener("lostpointercapture", end);
  }
  function release(e: PointerEvent) {
    if (e.pointerId === pointerId) drop?.(e);
  }
  element.addEventListener("pointerup", release);
  element.addEventListener("pointermove", motion);
  element.addEventListener("lostpointercapture", end);
}
const clamp = (v: number, max: number) => Math.max(0, Math.min(v, max));

const WS_EX_NOACTIVATE = 0x08000000;

function hasTaskbarEntry(w: DesktopWindow) {
  const WS_CHILD = 0x40000000,
    WS_EX_TOOLWINDOW = 0x80,
    WS_EX_APPWINDOW = 0x40000;
  if (w.guestHidden() || w.dwmCloaked() || w.owner === 0xfffffffd || w.style & WS_CHILD)
    return false;
  return (
    !!(w.exStyle & WS_EX_APPWINDOW) ||
    (!w.owner && !(w.exStyle & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)))
  );
}

export function ExecuteDesktop(props: ExecuteDesktopProps): JSX.Element {
  const recordRecentDocument = recentDocumentList(list => props.onRecentDocumentsChange?.(list));
  let recentGeneration = 0;
  let recentFileSystem = props.fileSystem;
  createEffect(() => props.fileSystem, fileSystem => {
    if (recentFileSystem === fileSystem) return;
    recentFileSystem = fileSystem;
    ++recentGeneration;
    recordRecentDocument(null);
  });
  async function updateRecentDocuments(
    fileSystem: ExecuteFileSystem, signal: AbortSignal, update: RecentDocumentUpdate,
  ) {
    if (signal.aborted || fileSystem !== props.fileSystem) return false;
    if (!update) {
      ++recentGeneration;
      recordRecentDocument(null);
      return true;
    }
    const generation = recentGeneration;
    const stat = await fileSystem.stat?.(update.path);
    if (stat?.kind !== "file" || signal.aborted ||
        fileSystem !== props.fileSystem || generation !== recentGeneration) return false;
    recordRecentDocument(update);
    return true;
  }
  const audioState = new EventTarget();
  createEffect(() => props.muted, () => { audioState.dispatchEvent(new Event("change")); });
  const [icons, setIcons] = createSignal<Shortcut[]>([]),
    [selected, select] = createSignal<Shortcut | null>(null);
  const [tasks, setTasks] = createSignal<Task[]>([]),
    [tray, setTray] = createSignal<TrayIcon[]>([]);
  const [menu, setMenu] = createSignal<MenuState | null>(null),
    [active, setActive] = createSignal<DesktopWindow | null>(null);
  const [windows, setWindows] = createSignal<DesktopWindow[]>([]);
  const applications = createMemo(() => {
    const result = new Map<string, { task: Task; windows: DesktopWindow[] }>();
    for (const task of tasks()) {
      if (!result.has(task.app)) result.set(task.app, { task, windows: [] });
    }
    for (const w of windows())
      if (hasTaskbarEntry(w)) result.get(w.app)?.windows.push(w);
    return result;
  });
  // Keep a departing task in the flex row until its slot has collapsed.
  const [taskSlots, setTaskSlots] = createSignal<Task[]>([]);
  createEffect(
    () =>
      [...applications().values()]
        .filter((entry) => entry.windows.length)
        .map((entry) => entry.task),
    (visible) => {
      setTaskSlots((previous) => [
        ...previous,
        ...visible.filter(
          (task) => !previous.some((slot) => slot.app === task.app),
        ),
      ]);
    },
  );
  function removeClosedSlot(app: string) {
    if (!applications().get(app)?.windows.length)
      setTaskSlots((slots) => slots.filter((task) => task.app !== app));
  }
  const [preview, setPreview] = createSignal<{
    app: string;
    anchor: number;
  } | null>(null);
  const livePreviewWindows = () =>
    applications().get(preview()?.app ?? "")?.windows ?? [];
  const [previewClosing, setPreviewClosing] = createSignal(false);
  const previewWindows = createMemo<DesktopWindow[]>((previous) => {
    if (!preview()) return [];
    const live = livePreviewWindows();
    return live.length ? live : (previous ?? []);
  });
  createEffect(
    () => !!preview() && !livePreviewWindows().length,
    (empty) => {
      if (empty) hidePreview();
    },
  );
  let previewTimer: number | undefined, peeked: DesktopWindow | undefined;
  function peek(w?: DesktopWindow) {
    // A thumbnail remains selectable even when its window disallows the
    // separate full-size taskbar peek. Moving to it dismisses previous peek.
    if (w && (w.dwmCloaked() || w.element.hasAttribute("data-dwm-no-peek"))) w = undefined;
    peeked?.element.removeAttribute("data-peek");
    peeked = w;
    area.toggleAttribute("data-peeking", !!w);
    w?.element.setAttribute("data-peek", "");
  }
  let keepPreview = false;
  function hidePreview() {
    keepPreview = false;
    clearTimeout(previewTimer);
    if (peeked) peek();
    if (preview() && !disposed) setPreviewClosing(true);
  }
  function leavePreview() {
    if (keepPreview) return;
    clearTimeout(previewTimer);
    previewTimer = window.setTimeout(hidePreview, 200);
  }
  function openPreview(app: string, button: HTMLElement, delay: number) {
    clearTimeout(previewTimer);
    if (currentMenu || !applications().get(app)?.windows.length) return;
    const show = () => {
      keepPreview = false;
      if (!button.isConnected || currentMenu) return;
      if (peeked) peek();
      const r = button.getBoundingClientRect(),
        desktop = root.getBoundingClientRect();
      setPreviewClosing(false);
      setPreview({
        app,
        anchor: ((r.left + r.width / 2 - desktop.left) / desktop.width) * 100,
      });
    };
    if (delay) previewTimer = window.setTimeout(show, delay);
    else show();
  }
  function closeWindow(w: DesktopWindow) {
    if (w.element.isConnected && !w.guestHidden())
      w.send({ kind: "close", tid: w.tid, hwnd: w.hwnd });
  }
  function taskContext(
    app: string,
    event: MouseEvent & { currentTarget: HTMLButtonElement },
  ) {
    event.preventDefault();
    hidePreview();
    const wins = applications().get(app)?.windows ?? [];
    if (!wins.length) return;
    const r = event.currentTarget.getBoundingClientRect();
    openMenu(event.clientX || r.left, r.top - 46, [
      {
        text: wins.length === 1 ? "Close window" : "Close all windows",
        run: () => {
          for (const w of [...wins].reverse()) closeWindow(w);
        },
      },
    ]);
  }
  const groups = new Set<AbortController>(),
    urls = new Set<string>();
  let root!: HTMLDivElement,
    area!: HTMLElement,
    serial = 0,
    z = 1,
    currentMenu: MenuState | null = null,
    disposed = false;
  const korean = () => props.locale === "ko_KR" ||
    (!props.locale && document.documentElement.lang.toLowerCase().startsWith("ko"));
  const shellIcons = createIconSource(() => props.fileShell ? props.fileShell.icons : undefined);
  const files = createFileShell({
    fs: () => props.fileSystem, config: () => props.fileShell, ko: korean,
    registry: () => props.registry,
    raise: () => ++z, blur: () => focusWindow(null),
    owner: (group, hwnd) => windows().find(w => w.group === group && w.hwnd === hwnd)?.element,
    launch(path) {
      const icon = icons().find(item => samePath(item.path,path));
      launch(icon?.spec ?? {path},icon);
    },
    contextMenu(selection, signal, offer) {
      const view = props.fileShell && props.fileShell.contextMenuHandlers;
      const {registry,fileSystem} = props;
      if (!view || !registry) return;
      void menuHandlers(registry,view,selection,signal).then(args => {
        if (!args || signal.aborted || registry !== props.registry || fileSystem !== props.fileSystem ||
            !props.fileShell || view !== props.fileShell.contextMenuHandlers) return;
        launch({path:"C:\\Windows\\System32\\shell-menu.exe",cwd:selection.folder,args},undefined,
          {view,signal,offer});
      }).catch(error => {
        if (!signal.aborted) (props.onError ?? console.error)(error);
      });
    },
  });
  onCleanup(() => {
    disposed = true;
    hidePreview();
    for (const w of windows()) w.taskbarMotion?.cancel();
    dismiss();
    for (const group of groups) group.abort();
    for (const url of urls) URL.revokeObjectURL(url);
  });
  function inPopup(node: EventTarget | null) {
    return node instanceof Element && node.closest(".execute-popup")?.parentElement === root;
  }
  function dismiss(id = 0) {
    const old = currentMenu;
    if (!old) return;
    const target = old.returnFocus;
    const menuFocused = inPopup(document.activeElement);
    currentMenu = null;
    setMenu(null);
    // Return keystrokes to the same guest control without taking focus from
    // a window the user has already activated outside the menu.
    if (!disposed && menuFocused && target && focused?.element.contains(target)) {
      target.focus({ preventScroll: true });
    }
    old.done?.(id);
  }
  function showMenu(next: MenuState) {
    currentMenu = next;
    setMenu(next);
    requestAnimationFrame(() => {
      if (currentMenu !== next) return;
      const popup = root.querySelector<HTMLElement>(".execute-popup");
      (popup?.querySelector<HTMLButtonElement>("button:not(:disabled)") ?? popup)
        ?.focus({ preventScroll: true });
    });
  }
  function openMenu(
    x: number,
    y: number,
    items: MenuItem[],
    done?: MenuState["done"],
    owner?: MenuState["owner"],
  ) {
    hidePreview();
    dismiss();
    const box = root.getBoundingClientRect();
    const input = document.activeElement;
    showMenu({
      items,
      done,
      owner,
      returnFocus: owner && focused?.group === owner.group && focused.tid === owner.tid &&
        input instanceof HTMLElement && focused.element.contains(input) ? input : undefined,
      x: clamp(x - box.left, box.width - 205),
      y: clamp(
        y - box.top,
        box.height - Math.min(box.height, items.length * 34 + 14),
      ),
    });
  }
  function position(el: HTMLElement, x: number, y: number) {
    el.style.left =
      clamp(x, area.clientWidth - Math.min(80, el.offsetWidth)) + "px";
    el.style.top = clamp(y, area.clientHeight - 36) + "px";
  }
  function tile(index: number): [number, number] {
    const rows = Math.max(1, Math.floor((area.clientHeight - 12) / 88));
    return [8 + Math.floor(index / rows) * 92, 8 + (index % rows) * 88];
  }
  // A shortcut and AutoRun can request the same image during one render.
  // Drop it before the next turn so later launches see the latest file.
  const imageReads = new Map<string, { fs: ExecuteFileSystem; promise: ReturnType<typeof readBytes> }>();
  function readImage(fs: ExecuteFileSystem, path: string) {
    const key = path.toLowerCase();
    const entry = imageReads.get(key);
    if (entry?.fs === fs) return entry.promise;
    const promise = readBytes(fs, path);
    imageReads.set(key, { fs, promise });
    queueMicrotask(() => {
      if (imageReads.get(key)?.promise === promise) imageReads.delete(key);
    });
    return promise;
  }
  function makeShortcut(
    fs: ExecuteFileSystem,
    spec: LaunchSpec,
    label: string,
    index: number,
  ): Shortcut {
    const { path } = spec;
    const [name, rename] = createSignal(label);
    const [src, setSrc] = createSignal<string>();
    // A data URL follows the shortcut's lifetime, including any running task.
    void readImage(fs, path)
      .then((bytes) => {
        if (!bytes || disposed) return;
        const blob = executableIcon(bytes);
        if (!blob) return;
        const reader = new FileReader();
        reader.onload = () => {
          if (!disposed) setSrc(String(reader.result));
        };
        reader.readAsDataURL(blob);
      })
      .catch((error) => (props.onError ?? console.error)(error));
    return {
      path,
      spec,
      name,
      rename,
      get src() {
        return src();
      },
      pos: tile(index),
    };
  }
  let previousFS: ExecuteFileSystem | undefined;
  createEffect(
    () => ({
      fs: props.fileSystem,
      items: props.shortcuts.map(shortcut => ({
        ...shortcut,
        path: windowsPath(shortcut.path),
      })),
    }),
    ({ fs, items }) => {
      const previous = new Map(
        (previousFS === fs ? untrack(icons) : []).map((icon) => [
          icon.path.toLowerCase(),
          icon,
        ]),
      );
      const next = new Map<string, Shortcut>();
      for (const { label, ...spec } of items) {
        const key = spec.path.toLowerCase();
        if (next.has(key)) continue;
        const name = label ?? appName(spec.path);
        const icon = previous.get(key) ?? makeShortcut(fs, spec, name, next.size);
        icon.spec = spec;
        icon.rename(name);
        next.set(key, icon);
      }
      previousFS = fs;
      setIcons([...next.values()]);
      const current = untrack(selected);
      if (current && next.get(current.path.toLowerCase()) !== current)
        select(null);
    },
  );
  let didAutoRun = false;
  createEffect(
    () => props.autoRun,
    (autoRun) => {
      if (didAutoRun || autoRun === undefined) return;
      didAutoRun = true;
      const spec = typeof autoRun === "string" ? { path: autoRun } : autoRun;
      untrack(() => launch(spec));
    },
  );
  function taskButton(w: DesktopWindow) {
    return root.querySelector<HTMLElement>(
      `.execute-task[data-app="${CSS.escape(w.app)}"]`,
    );
  }
  function bounceTaskIcon(button: HTMLElement | null, distance: number) {
    const icon = button?.querySelector<HTMLElement>(".execute-app-icon");
    if (!icon || matchMedia("(prefers-reduced-motion: reduce)").matches) return;
    const start = getComputedStyle(icon).transform;
    for (const animation of icon.getAnimations()) animation.cancel();
    const peak = `translateY(${distance}px)`;
    // The reference icon holds at the peak, then settles past its baseline.
    icon.animate(
      [
        { transform: start },
        { transform: peak, offset: 0.13 },
        { transform: peak, offset: 0.5 },
        { transform: `translateY(${-Math.sign(distance)}px)`, offset: 0.71 },
        { transform: "translateY(0)" },
      ],
      { duration: 480 },
    );
  }
  let focused: DesktopWindow | null = null;
  function focusWindow(w: DesktopWindow | null) {
    if (w?.dwmCloaked() || w === focused) return;
    if (w) files.deactivate();
    if (focused) {
      focused.snapPreview?.remove();
      focused.snapPreview = undefined;
      focused.element.removeAttribute("data-active");
      focused.send({
        kind: "deactivate",
        tid: focused.tid,
        hwnd: focused.hwnd,
      });
    }
    focused = w;
    setActive(w);
    if (!w) return;
    w.element.setAttribute("data-active", "");
    w.element.style.zIndex = String(++z);
    w.send({ kind: "activate", tid: w.tid, hwnd: w.hwnd });
  }
  const focusListeners = new AbortController();
  onSettled(() => {
    // Shrinking the flyout can move it out from under a stationary pointer.
    // Dismiss after the next deliberate move outside, or the usual click/Escape.
    document.addEventListener(
      "pointermove",
      (e) => {
        if (
          !keepPreview ||
          !(e.target instanceof Element) ||
          e.target.closest(".execute-task,.execute-previews")
        )
          return;
        keepPreview = false;
        leavePreview();
      },
      { signal: focusListeners.signal },
    );
    window.addEventListener(
      "blur",
      () => {
        hidePreview();
        focusWindow(null);
      },
      {
        signal: focusListeners.signal,
      },
    );
    window.addEventListener(
      "focus",
      () => {
        const active = document.activeElement;
        const control = inPopup(active) ? currentMenu?.returnFocus ?? null : active;
        const w = windows().find((w) => w.element.contains(control));
        if (w && !w.element.hidden) focusWindow(w);
      },
      { signal: focusListeners.signal },
    );
  });
  onCleanup(() => focusListeners.abort());
  function focusClient(w: DesktopWindow) {
    const current = document.activeElement;
    if (current instanceof HTMLCanvasElement && w.element.contains(current)) return;
    w.canvas.focus({ preventScroll: true });
  }
  function activate(w: DesktopWindow) {
    if (!w.guestHidden()) activateVisible(w);
  }
  function activateVisible(w: DesktopWindow) {
    if (files.activateOwner(w.group,w.hwnd)) return;
    if (!w.element.isConnected || w.element.inert || w.dwmCloaked()) return;
    if (w.element.hidden || w.taskbarMotion?.id === "minimize")
      moveWindowToTaskbar(w, false);
    // A drop-down list must appear above its owner while keyboard focus
    // stays on the control. Activating it sends WM_KILLFOCUS to the combo.
    if (w.exStyle & WS_EX_NOACTIVATE) {
      w.element.style.zIndex = String(++z);
      return;
    }
    focusClient(w);
    focusWindow(w);
  }
  function restoreAfterClose(w: DesktopWindow, hadFocus = false) {
    // Removing a frame without a closing animation can fire focusout before
    // the shell receives the event. An explicit owner may already have focus.
    if (focused ? focused !== w : !hadFocus) return;
    focusWindow(null);
    // Finish retiring all surfaces of an exiting process before choosing the
    // next window. A guest's own activation or a focused shell control wins.
    queueMicrotask(() => {
      if (disposed || focused || currentMenu || !document.hasFocus()) return;
      const active = document.activeElement;
      if (active && active !== document.body && !w.element.contains(active)) return;
      let next: DesktopWindow | undefined;
      for (const candidate of windows()) {
        const frame = candidate.element;
        if (
          candidate === w || !frame.isConnected || frame.hidden || frame.inert ||
          candidate.guestHidden() || candidate.dwmCloaked() ||
          candidate.taskbarMotion?.id === "minimize" || (candidate.exStyle & WS_EX_NOACTIVATE)
        ) continue;
        if (!next || +frame.style.zIndex > +next.element.style.zIndex) next = candidate;
      }
      if (next) activateVisible(next);
    });
  }
  function minimizeWindow(w: DesktopWindow) {
    if (!w.element.hidden && w.taskbarMotion?.id !== "minimize")
      moveWindowToTaskbar(w, true);
  }
  function moveWindowToTaskbar(w: DesktopWindow, minimize: boolean) {
    const frame = w.element;
    const button = taskButton(w);
    const visible = !frame.hidden && frame.getBoundingClientRect();
    w.taskbarMotion?.cancel();
    w.taskbarMotion = undefined;
    frame.hidden = false;
    function finish() {
      frame.hidden = minimize;
      if (minimize && focused === w) focusWindow(null);
    }
    if (
      !button ||
      frame.hasAttribute("data-dwm-no-transitions") ||
      matchMedia("(prefers-reduced-motion: reduce)").matches
    ) {
      finish();
      return;
    }
    const full = frame.getBoundingClientRect();
    const target = button.getBoundingClientRect();
    const normal = { transform: "none", transformOrigin: "0 0" };
    const at = (x: number, y: number, scale: number) => ({
      transform: `translate(${x - full.x}px, ${y - full.y}px) scale(${scale})`,
      transformOrigin: "0 0",
    });
    const folded = at(
      target.x + target.width / 2,
      target.y + target.height / 2,
      0,
    );
    const from =
      visible && full.width
        ? at(visible.x, visible.y, visible.width / full.width)
        : folded;
    // Scale samples from Microsoft's 50 fps minimize/restore reference.
    // Both directions target the same icon, with a longer settling phase on restore.
    const animation = frame.animate([from, minimize ? folded : normal], {
      id: minimize ? "minimize" : "restore",
      duration: minimize ? 180 : 340,
      easing: minimize
        ? "linear(0, .01 22%, .055 44%, .17 66%, .42 78%, .72 89%, 1)"
        : "linear(0, .08 6%, .29 12%, .58 18%, .74 30%, .84 42%, .94 60%, .985 78%, 1)",
    });
    bounceTaskIcon(button, minimize ? 4 : -4);
    w.taskbarMotion = animation;
    animation.onfinish = () => {
      if (w.taskbarMotion !== animation) return;
      w.taskbarMotion = undefined;
      finish();
    };
  }
  function removeIcon(icon: Shortcut) {
    props.onShortcutRemove?.(icon.path);
    select(null);
    // Running windows can still use this image until the desktop is disposed.
  }
  function rename(icon: Shortcut) {
    if (!props.onShortcutRename) return;
    const field = icon.element?.querySelector("input");
    if (!field) return;
    field.value = icon.name();
    field.hidden = false;
    field.focus();
    field.select();
  }
  function iconMenu(e: MouseEvent, icon: Shortcut) {
    e.preventDefault();
    e.stopPropagation();
    select(icon);
    openMenu(e.clientX, e.clientY, [
      { text: "Open", run: () => launch(icon.spec, icon) },
      ...(props.onShortcutRename
        ? [{ text: "Rename", run: () => rename(icon) }]
        : []),
      ...(props.onShortcutRemove
        ? [{ text: "Delete", run: () => removeIcon(icon) }]
        : []),
    ]);
  }
  function arrange() {
    [...icons()]
      .sort((a, b) => a.name().localeCompare(b.name()))
      .forEach((icon, i) => icon.element && position(icon.element, ...tile(i)));
  }
  function launch(
    spec: LaunchSpec,
    icon: AppIcon = { name: () => appName(spec.path) },
    helper?: MenuHost,
  ) {
    const controller = new AbortController(),
      group = ++serial;
    groups.add(controller);
    const same = (item: { group: number }) => item.group === group;
    const trayURLs = new Map<string, string>();
    const programByPid = new Map<number, string>();
    let trayPoint: Point | null = null;
    let offered = false, invoked = false;
    function events(e: ShellEvent, send: SendCommand) {
      if (disposed) return;
      const match = (item: { group: number; pid: number }) =>
        same(item) && "pid" in e && item.pid === e.pid;
      const win = windows().find(
        (w) => same(w) && "hwnd" in e && w.hwnd === e.hwnd,
      );
      if (e.kind === "processStarted") {
        const app = e.path.toLowerCase();
        programByPid.set(e.pid, app);
        setTasks((list) => [
          ...list,
          { app, group, pid: e.pid, name: e.path, icon },
        ]);
      }
      if (e.kind === "surfaceOpen") {
        const [guestHidden, setGuestHidden] = createSignal(
          !(e.style & 0x10000000),
        );
        const [dwmCloaked, setDwmCloaked] = createSignal(e.element.hasAttribute("data-dwm-cloaked"));
        const w: DesktopWindow = {
          ...e,
          group,
          send,
          app: programByPid.get(e.pid)!,
          guestHidden,
          setGuestHidden,
          dwmCloaked,
          setDwmCloaked,
        };
        setWindows((list) => [...list, w]);
        if (e.icon) {
          w.captionURL = URL.createObjectURL(
            new Blob([e.icon], { type: "image/x-icon" }),
          );
          urls.add(w.captionURL);
        }
        w.caption.prepend(createAppIcon(w.captionURL ?? icon.src));
        w.element.addEventListener("focusin", () => focusWindow(w));
        w.element.addEventListener("focusout", (event) => {
          // TrackPopupMenu moves DOM focus, but the owner remains active.
          if (currentMenu?.returnFocus && w.element.contains(currentMenu.returnFocus) &&
              inPopup(event.relatedTarget)) return;
          if (
            focused === w &&
            !w.element.contains(event.relatedTarget as Node | null)
          )
            focusWindow(null);
        });
        w.element.addEventListener(
          "pointerdown",
          (event) => {
            if (!(event.target instanceof Element)) return;
            if (
              !event.target.closest(
                "button,summary,canvas,input,select,textarea",
              )
            ) {
              // Don't let the browser refocus the outer section on mousedown.
              event.preventDefault();
              focusClient(w);
            }
          },
          true,
        );
        const minimize = document.createElement("button");
        minimize.setAttribute("aria-label", "Minimize window");
        minimize.dataset.control = "minimize";
        minimize.hidden = true;
        minimize.onclick = () => minimizeWindow(w);
        w.caption.insertBefore(minimize, w.caption.lastChild);
        w.caption.onpointerdown = (event) => {
          if (event.target instanceof Element && event.target.closest("button"))
            return;
          activate(w);
          if (!event.isPrimary || event.button !== 0) return;
          const frame = w.element;
          const bounds = frame.getBoundingClientRect();
          const fraction = (event.clientX - bounds.left) / bounds.width;
          const gripY = event.clientY - bounds.top;
          let gripX = event.clientX - bounds.left;
          let maximized = frame.hasAttribute("data-maximized");
          let moved = false;
          const clearGlass = () => {
            w.snapPreview?.remove();
            w.snapPreview = undefined;
          };
          const atTop = (x: number, y: number, r: DOMRect) =>
            y <= r.top + 5 &&
            x >= r.left &&
            x <= r.right &&
            !!frame.querySelector('[data-control="maximize"]:not([hidden])');
          w.caption.addEventListener("lostpointercapture", clearGlass, {
            once: true,
          });
          drag(
            w.caption,
            event,
            (dx, dy) => {
              if (!moved && (maximized ? dy < 5 : Math.hypot(dx, dy) < 5))
                return;
              moved = true;
              const areaBounds = area.getBoundingClientRect();
              const place = () =>
                position(
                  frame,
                  event.clientX + dx - areaBounds.left - gripX,
                  event.clientY + dy - areaBounds.top - gripY,
                );
              if (maximized) {
                w.setMaximized(false, () => {
                  gripX = fraction * frame.offsetWidth;
                  place();
                });
                maximized = frame.hasAttribute("data-maximized");
              } else {
                place();
              }
              if (atTop(event.clientX + dx, event.clientY + dy, areaBounds)) {
                if (!w.snapPreview) {
                  const glass = document.createElement("div");
                  glass.className = "execute-snap-preview";
                  glass.setAttribute("aria-hidden", "true");
                  glass.style.zIndex = frame.style.zIndex;
                  const r = frame.getBoundingClientRect();
                  glass.style.setProperty(
                    "--snap-inset",
                    [
                      r.top - areaBounds.top,
                      areaBounds.right - r.right,
                      areaBounds.bottom - r.bottom,
                      r.left - areaBounds.left,
                    ]
                      .map((n) => Math.max(0, n) + "px")
                      .join(" "),
                  );
                  frame.before(glass);
                  w.snapPreview = glass;
                }
              } else clearGlass();
            },
            (up) => {
              const areaBounds = area.getBoundingClientRect();
              clearGlass();
              if (moved && atTop(up.clientX, up.clientY, areaBounds))
                w.setMaximized(true);
            },
          );
        };
        activate(w);
      }
      if (e.kind === "dwmPeekPolicy" && e.disabled && win && peeked === win) {
        peek();
      }
      if (e.kind === "dwmCloak" && win) {
        win.setDwmCloaked(e.cloaked);
        if (e.cloaked && peeked === win) peek();
        if (e.cloaked && focused === win) focusWindow(null);
      }
      if (e.kind === "surfaceMinimized" && win) {
        if (e.minimized) minimizeWindow(win);
        else activate(win);
      }
      if (e.kind === "surfaceShown" && win) {
        win.setGuestHidden(false);
        // ShowWindow has made the frame visible. Solid still returns the
        // previous visibility during this turn, leaving keys on the launcher.
        activateVisible(win);
      }
      if (e.kind === "surfaceHidden" && win) {
        if (peeked === win) peek();
        win.setGuestHidden(true);
        restoreAfterClose(win, e.hadFocus);
      }
      if (
        e.kind === "surfaceClosed" ||
        e.kind === "processClosed" ||
        e.kind === "drained"
      ) {
        for (const w of windows()) {
          if (
            (e.kind === "drained" && same(w)) ||
            (e.kind === "processClosed" && match(w)) ||
            (e.kind === "surfaceClosed" && w === win)
          ) {
            restoreAfterClose(w, e.kind === "surfaceClosed" && e.hadFocus);
            if (w.captionURL) {
              URL.revokeObjectURL(w.captionURL);
              urls.delete(w.captionURL);
            }
            if (peeked === w) peek();
            w.taskbarMotion?.cancel();
            setWindows((list) => list.filter((item) => item !== w));
          }
        }
        if (e.kind === "processClosed")
          setTasks((list) => list.filter((t) => !match(t)));
        if (e.kind === "drained") {
          for (const url of trayURLs.values()) {
            URL.revokeObjectURL(url);
            urls.delete(url);
          }
          trayURLs.clear();
          groups.delete(controller);
          setTasks((list) => list.filter((t) => !same(t)));
          setTray((list) => list.filter((t) => !same(t)));
          if (currentMenu?.owner?.group === group) dismiss();
        }
      }
      if (e.kind === "trayRemove" || e.kind === "trayIcon") {
        const src =
          e.kind === "trayIcon" && e.image
            ? URL.createObjectURL(new Blob([e.image], { type: "image/x-icon" }))
            : undefined;
        const old = trayURLs.get(e.key);
        if (old) {
          URL.revokeObjectURL(old);
          urls.delete(old);
          trayURLs.delete(e.key);
        }
        if (src) {
          urls.add(src);
          trayURLs.set(e.key, src);
        }
        setTray((list) => {
          const rest = list.filter((t) => !(same(t) && t.key === e.key));
          if (e.kind === "trayIcon")
            rest.push({
              ...e,
              group,
              icon,
              src,
              invoke(event, context) {
                const box = event.currentTarget.getBoundingClientRect();
                trayPoint = {
                  x: event.clientX || box.left,
                  y: event.clientY || box.top,
                };
                send({ kind: "trayInput", key: e.key, context, ...trayPoint });
              },
            });
          return rest;
        });
      }
      if (e.kind === "popup") {
        // The hidden STA owner uses (-1,-1) for the extension menu. A
        // command may open further windows or normal menus of its own.
        if (helper && !offered && e.x === -1 && e.y === -1) {
          offered = true;
          const answer = (id: number) => {
            invoked = id !== 0;
            send({kind:"popupResult",tid:e.tid,id});
          };
          if (helper.signal.aborted) answer(0);
          else helper.offer(e.items,answer);
          return;
        }
        openMenu(
          trayPoint?.x ?? e.x,
          trayPoint?.y ?? e.y,
          e.items,
          (id) => send({ kind: "popupResult", tid: e.tid, id }),
          { group, tid: e.tid },
        );
        trayPoint = null;
      }
      if (
        e.kind === "popupClosed" &&
        currentMenu?.owner?.tid === e.tid &&
        currentMenu.owner.group === group
      )
        dismiss();
    }
    const fileSystem = props.fileSystem;
    void runExecutable(spec, {
      readImage: helper ? () => menuHostImage(helper.view,props.assetsURL,controller.signal) : readImage,
      assetsURL: props.assetsURL,
      audioState,
      isMuted: () => !!props.muted,
      d3d9FrameBudgetMs: props.d3d9FrameBudgetMs,
      tier2: props.tier2,
      tier3: props.tier3,
      onPulmu: props.onPulmu,
      locale: props.locale,
      fileSystem,
      filePicker: props.filePicker ?? (files.enabled() ? files.picker(group,
        (props.fileShell && props.fileShell.initialFolder) || spec.cwd || parent(spec.path)) : undefined),
      revealFiles: files.enabled() ? files.reveal : undefined,
      updateRecentDocuments: update => updateRecentDocuments(fileSystem, controller.signal, update),
      registry: props.registry,
      dataProtectionKey: props.dataProtectionKey,
      network: props.network,
      printer: props.printer,
      dllSearch: props.dllSearch,
      apiSetSchema: props.apiSetSchema,
      display: area,
      onOutput: props.onOutput,
      signal: controller.signal,
      openGuestUri: props.openGuestUri,
      onShellEvent: events,
    })
      .then((code) => {
        if (controller.signal.aborted) return;
        if (!helper) props.onExit?.(code);
        else if (code >>> 31 && (invoked || !helper.signal.aborted))
          (props.onError ?? console.error)(new Error("Shell extension failed (0x" + (code >>> 0).toString(16) + ")"));
      }, (err) => {
        if (!controller.signal.aborted && (invoked || !helper?.signal.aborted)) (props.onError ?? console.error)(err);
      })
      .finally(() => {
        if (!windows().some(same) && !tasks().some(same))
          groups.delete(controller);
      });
  }
  function showTask(app: string, event: ButtonEvent) {
    const wins = applications().get(app)?.windows ?? [];
    if (wins.length === 1) {
      hidePreview();
      activate(wins[0]);
    } else if (wins.length > 1) openPreview(app, event.currentTarget, 0);
  }
  function menuItem(item: MenuItem) {
    if ((item.flags ?? 0) & 0x800) return <hr />;
    const label = item.text.replace(/&&|&/g, (m) => (m === "&&" ? "&" : ""));
    return (
      <button
        role="menuitem"
        disabled={!!((item.flags ?? 0) & 3)}
        onClick={() => {
          if (currentMenu && item.children?.length) {
            showMenu({ ...currentMenu, items: item.children });
            return;
          }
          dismiss(item.id);
          item.run?.();
        }}
      >
        {(item.flags ?? 0) & 8 ? "✓ " : ""}
        {label}
        {item.children?.length ? " ›" : ""}
      </button>
    );
  }
  return (
    <div
      ref={root}
      class="execute-desktop"
      onPointerDown={(e) => {
        if (!e.target.closest(".execute-popup")) dismiss();
        if (!e.target.closest(".execute-task,.execute-previews")) hidePreview();
      }}
      onKeyDown={(e) => {
        if (e.target.closest(".es-shell")) return;
        if (files.enabled() && (e.metaKey || e.ctrlKey && e.shiftKey) && e.key.toLowerCase() === "e" &&
            e.target.tagName !== "INPUT") {
          e.preventDefault();
          files.explorer();
          return;
        }
        if (e.key === "Escape" && preview()) {
          const app = preview()!.app;
          hidePreview();
          if (e.target.closest(".execute-previews"))
            root
              .querySelector<HTMLButtonElement>(
                `.execute-task[data-app="${CSS.escape(app)}"]`,
              )
              ?.focus();
          e.stopPropagation();
        }
        if (e.key === "Escape" && currentMenu) {
          e.preventDefault();
          e.stopPropagation();
          dismiss();
        }
      }}
    >
      <main
        ref={area}
        class="execute-workarea"
        aria-label="Desktop"
        onPointerDown={(e) => {
          if (e.target === area) select(null);
        }}
        onContextMenu={(e) => {
          if (e.target !== area) return;
          e.preventDefault();
          openMenu(e.clientX, e.clientY, [
            ...(props.desktopMenuItems ?? []).map((item) => ({
              text: item.label,
              run: item.onSelect,
            })),
            ...(files.enabled() ? [{ text: korean() ? "파일 탐색기" : "File Explorer", run: () => files.explorer() }] : []),
            { text: "Sort by name", run: arrange },
          ]);
        }}
      >
        <For each={icons()}>
          {(icon) => (
            <div
              ref={(el) => (icon.element = el)}
              class="execute-shortcut"
              role="button"
              tabindex={0}
              aria-label={icon.name()}
              data-selected={selected() === icon}
              style={{ left: icon.pos[0] + "px", top: icon.pos[1] + "px" }}
              onPointerDown={(e) => {
                if (e.target.tagName === "INPUT") return;
                select(icon);
                const el = e.currentTarget,
                  x = el.offsetLeft,
                  y = el.offsetTop;
                drag(el, e, (dx, dy) => position(el, x + dx, y + dy));
              }}
              onDblClick={() => launch(icon.spec, icon)}
              onContextMenu={(e) => iconMenu(e, icon)}
              onKeyDown={(e) => {
                if (e.target.tagName === "INPUT") return;
                if (e.key === "Enter") launch(icon.spec, icon);
                if (e.key === "Delete") removeIcon(icon);
                if (e.key === "F2") rename(icon);
              }}
            >
              {createAppIcon(icon.src)}
              <span>{icon.name()}</span>
              <input
                hidden
                aria-label="Shortcut name"
                onBlur={(e) => {
                  const value = e.currentTarget.value.trim();
                  if (value && value !== icon.name())
                    props.onShortcutRename?.(icon.path, value);
                  e.currentTarget.hidden = true;
                }}
                onKeyDown={(e) => {
                  if (e.key === "Escape") e.currentTarget.value = icon.name();
                  if (["Escape", "Enter"].includes(e.key))
                    e.currentTarget.blur();
                }}
              />
            </div>
          )}
        </For>
        <IconSource value={shellIcons}>
          <For each={files.windows()}>{win => <ShellWindow host={files} win={win}/>}</For>
        </IconSource>
      </main>
      <footer class="execute-taskbar">
        <div class="execute-tasks">
          {props.taskbarStart}
          {files.enabled() && <IconSource value={shellIcons}><ExplorerTask host={files} ko={korean()}/></IconSource>}
          <For each={taskSlots()}>
            {(slot) => {
              const app = slot.app;
              const entry = () => applications().get(app);
              const taskIcon = createMemo(() =>
                slot.icon.src ?? entry()?.windows.find((w) => w.captionURL)?.captionURL,
              );
              const leaving = () => !entry()?.windows.length;
              return (
                <div
                  class="execute-task-slot"
                  data-leaving={leaving()}
                  inert={leaving()}
                  onAnimationEnd={(e) => {
                    if (
                      e.target === e.currentTarget &&
                      e.animationName === "execute-slot-out"
                    )
                      removeClosedSlot(app);
                  }}
                >
                  <button
                    aria-label={slot.name}
                    class="execute-task"
                    data-app={app}
                    data-stacked={(entry()?.windows.length ?? 0) > 1}
                    data-active={active()?.app === app}
                    aria-haspopup="dialog"
                    aria-expanded={
                      !previewClosing() &&
                      preview()?.app === app &&
                      previewWindows().length > 0
                        ? "true"
                        : "false"
                    }
                    onPointerEnter={(e) => {
                      if (e.pointerType !== "touch")
                        openPreview(app, e.currentTarget, preview() ? 0 : 350);
                    }}
                    onPointerLeave={leavePreview}
                    onContextMenu={(e) => taskContext(app, e)}
                    onKeyDown={(e) => {
                      if (e.key === "ArrowUp") {
                        e.preventDefault();
                        openPreview(app, e.currentTarget, 0);
                        requestAnimationFrame(() =>
                          root
                            .querySelector<HTMLButtonElement>(
                              ".execute-thumbnail-select",
                            )
                            ?.focus(),
                        );
                      }
                    }}
                    onClick={(e) => showTask(app, e)}
                  >
                    <span class="execute-task-plates" aria-hidden="true" />
                    {createAppIcon(taskIcon())}
                  </button>
                </div>
              );
            }}
          </For>
        </div>
        <div class="execute-tray" aria-label="Notification area">
          <For each={tray()}>
            {(t) => (
              <button
                title={t.tip || t.icon.name()}
                aria-label={t.tip || t.icon.name()}
                onClick={(e) => t.invoke(e, false)}
                onContextMenu={(e) => {
                  e.preventDefault();
                  t.invoke(e, true);
                }}
              >
                {createAppIcon(t.src || t.icon.src)}
              </button>
            )}
          </For>
        </div>
      </footer>
      {preview() && previewWindows().length > 0 && (
        <div
          class="execute-previews"
          data-leaving={previewClosing()}
          inert={previewClosing()}
          onAnimationEnd={(e) => {
            if (
              e.target === e.currentTarget &&
              e.animationName === "execute-flyout-out" &&
              previewClosing()
            ) {
              setPreview(null);
              setPreviewClosing(false);
            }
          }}
          role="dialog"
          aria-label="Window previews"
          style={{
            "--preview-width": previewWindows().length * 208 + 12 + "px",
            "--anchor": preview()!.anchor + "%",
          }}
          onPointerEnter={() => clearTimeout(previewTimer)}
          onPointerLeave={leavePreview}
          onFocusOut={(e) => {
            if (
              !keepPreview &&
              !e.currentTarget.contains(e.relatedTarget as Node | null)
            )
              hidePreview();
          }}
          onKeyDown={(e) => {
            if (e.key === "Tab") keepPreview = false;
            if (!["ArrowLeft", "ArrowRight"].includes(e.key)) return;
            e.preventDefault();
            const items = [
              ...e.currentTarget.querySelectorAll<HTMLButtonElement>(
                ".execute-thumbnail-select",
              ),
            ];
            const index = items.findIndex((b) =>
              b.closest(".execute-thumbnail")?.contains(e.target),
            );
            items[
              (index + (e.key === "ArrowRight" ? 1 : -1) + items.length) %
                items.length
            ]?.focus();
          }}
        >
          <For each={previewWindows()}>
            {(w) => (
              <WindowThumbnail
                surface={w}
                title={w.title || applications().get(w.app)?.task.name || ""}
                icon={w.captionURL ?? applications().get(w.app)?.task.icon.src}
                peek={(enabled) => {
                  if (enabled) peek(w);
                  else if (peeked === w) peek();
                }}
                select={() => {
                  hidePreview();
                  activate(w);
                }}
                close={() => {
                  const cards = previewWindows();
                  if (cards.length > 1) {
                    keepPreview = true;
                    clearTimeout(previewTimer);
                    const index = cards.indexOf(w);
                    const next =
                      index + 1 < cards.length ? index + 1 : index - 1;
                    root
                      .querySelectorAll<HTMLButtonElement>(
                        ".execute-thumbnail-select",
                      )
                      [next]?.focus({ preventScroll: true });
                  }
                  closeWindow(w);
                }}
              />
            )}
          </For>
        </div>
      )}
      {menu() && (
        <div
          class="execute-popup"
          role="menu"
          tabindex={-1}
          style={{ left: menu()!.x + "px", top: menu()!.y + "px" }}
          onKeyDown={(e) => {
            if (!["ArrowDown", "ArrowUp"].includes(e.key)) return;
            e.preventDefault();
            const buttons = [
              ...e.currentTarget.querySelectorAll<HTMLButtonElement>(
                "button:not(:disabled)",
              ),
            ];
            buttons[
              (buttons.findIndex(
                (button) => button === document.activeElement,
              ) +
                (e.key === "ArrowDown" ? 1 : -1) +
                buttons.length) %
                buttons.length
            ]?.focus();
          }}
        >
          <For each={menu()!.items}>{menuItem}</For>
        </div>
      )}
    </div>
  );
}
