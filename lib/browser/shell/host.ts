import { createEffect, createSignal, onCleanup } from "solid-js";
import type { ExtensionProvider } from "./extensions";
import type { ExecuteRegistry } from "../registry";
import { folderPlaces, type Place } from "./places";
import type { ExecuteFileReveal, ExecuteFileSystem } from "../file-system";
import type { GuestFilePickerNotify, GuestFilePickerProvider, GuestFilePickerRequest, GuestFilePickerResult } from "../file-picker";
import { canBrowse, parent, samePath, ShellError, Workspace, type ExecuteFileShell, type ShellItem } from "./workspace";

export interface FileWindow {
  id: number;
  workspace: Workspace;
  places: () => readonly Place[];
  ko: boolean;
  request?: GuestFilePickerRequest;
  notify?: GuestFilePickerNotify;
  group?: number;
  signal: AbortSignal;
  element?: HTMLDialogElement;
  visible: () => boolean;
  show: (visible: boolean) => void;
  title: () => string;
  setTitle: (name: string) => void;
  initial?: ExecuteFileReveal;
  start?: string;
  open: (path: string) => Promise<void>;
  ready: (success: boolean) => void;
  close: (result?: GuestFilePickerResult) => void;
}

interface ShellEnvironment {
  fs: () => ExecuteFileSystem;
  registry: () => ExecuteRegistry | undefined;
  config: () => ExecuteFileShell | false | undefined;
  ko: () => boolean;
  raise: () => number;
  blur: () => void;
  owner: (group: number, hwnd: number) => HTMLElement | undefined;
  launch: (path: string) => void;
  contextMenu: ExtensionProvider;
}

export function createFileShell(env: ShellEnvironment) {
  const [windows, setWindows] = createSignal<FileWindow[]>([]);
  const [active, setActive] = createSignal<FileWindow | undefined>(undefined);
  const [clipboard, setClipboard] = createSignal<{
    workspace: Workspace; items: ShellItem[]; cut: boolean;
  } | undefined>(undefined);
  const enabled = () => env.config() !== false && canBrowse(env.fs());
  const instances = new Set<FileWindow>();
  const blocked = new Map<HTMLElement, { inert: boolean; count: number }>();
  let uid = 0, current: FileWindow | undefined;

  function deactivate() {
    current = undefined;
    setActive(undefined);
  }
  function raise(win: FileWindow) {
    if (win.signal.aborted) return;
    win.show(true);
    if (win.element) win.element.style.zIndex = String(env.raise());
    if (current === win) return;
    env.blur();
    setActive(current = win);
  }
  function focus(win: FileWindow) {
    raise(win);
    requestAnimationFrame(() => {
      if (current !== win || !win.element?.isConnected || win.element.contains(document.activeElement)) return;
      win.element.querySelector<HTMLElement>("[data-filename], .es-tab:not([hidden]) .es-list")?.focus({preventScroll:true});
    });
  }
  function minimize(win: FileWindow) {
    if (win.request) return;
    win.show(false);
    if (current === win) deactivate();
  }
  function activateOwner(group: number, hwnd: number) {
    const dialog = Array.from(instances).findLast(w => w.group === group && w.request?.owner === hwnd);
    if (dialog) focus(dialog);
    return !!dialog;
  }
  function closeAll() {
    for (const win of instances) win.close();
  }
  createEffect(() => [env.fs(),env.config()] as const, ([fs, config]) => {
    if (clipboard()?.workspace.fs !== fs || config === false) setClipboard(undefined);
    for (const win of instances) {
      try {
        if (win.workspace.fs !== fs || config === false || win.workspace.initial !== config?.initialFolder ||
          win.workspace.root !== new Workspace(win.workspace.fs, config, win.request?.root).root) win.close();
      } catch { win.close(); }
    }
  });
  onCleanup(closeAll);

  function create(options: {
    notify?: GuestFilePickerNotify;
    request?: GuestFilePickerRequest; group?: number; signal?: AbortSignal; start?: string;
    initial?: ExecuteFileReveal; ready?: (success: boolean) => void; finish?: (value: GuestFilePickerResult) => void;
  }) {
    const fs = env.fs(), config = env.config();
    if (config === false || !canBrowse(fs) || options.signal?.aborted) {
      options.ready?.(false);
      options.finish?.({kind:"cancel"});
      return;
    }
    const {request, group} = options;
    const workspace = new Workspace(fs, config, request?.root);
    const controller = new AbortController();
    const [places,setPlaces] = createSignal<readonly Place[]>([]);
    const registry = env.registry();
    if (registry) void folderPlaces(workspace,registry,env.ko(),controller.signal).then(entries => {
      if (!controller.signal.aborted && registry === env.registry()) setPlaces(entries);
    }).catch(error => { if (!controller.signal.aborted) console.error(error); });
    const owner = request?.owner && group !== undefined ? env.owner(group,request.owner) : undefined;
    const previous = document.activeElement instanceof HTMLElement ? document.activeElement : undefined;
    const [visible, show] = createSignal(true);
    const [title, setTitle] = createSignal("");
    if (owner) {
      const lock = blocked.get(owner) ?? {inert:owner.inert,count:0};
      ++lock.count;
      blocked.set(owner,lock);
      owner.inert = true;
    }
    const win: FileWindow = {
      id: ++uid, visible, show, title, setTitle, workspace, places, ko:env.ko(),
      group, request, notify:options.notify, start:options.start, initial:options.initial, signal:controller.signal,
      ready:success => options.ready?.(success),
      async open(path) {
        const entry = await workspace.item(path);
        if (controller.signal.aborted) return;
        if (entry?.kind !== "file") throw new ShellError("missing");
        if (/\.exe$/i.test(entry.path)) return env.launch(entry.path);
        if (await config?.openFile?.(entry.path)) return;
        throw new ShellError("unassociated");
      },
      close(result = {kind:"cancel"}) {
        if (!instances.delete(win)) return;
        controller.abort();
        const restore = current === win;
        if (restore) deactivate();
        if (owner) {
          const lock = blocked.get(owner);
          if (lock && !--lock.count) {
            owner.inert = lock.inert;
            blocked.delete(owner);
          }
        }
        setWindows(list => list.filter(entry => entry !== win));
        if (restore && previous?.isConnected && !previous.closest("[inert]")) previous.focus({preventScroll:true});
        options.ready?.(false);
        options.finish?.(result);
      },
    };
    instances.add(win);
    options.signal?.addEventListener("abort", () => win.close(), {once:true, signal:controller.signal});
    setWindows(list => [...list,win]);
    return win;
  }
  function picker(group: number, start?: string): GuestFilePickerProvider {
    return (request,signal,notify) => new Promise((finish,reject) => {
      try { create({request, signal, notify, group, finish, start}); }
      catch (error) {
        if (error instanceof ShellError) finish({kind:"cancel"});
        else reject(error);
      }
    });
  }
  async function reveal(initial: ExecuteFileReveal) {
    try {
      if (!initial.items.every(path => samePath(parent(path),initial.folder))) return false;
      return await new Promise<boolean>(ready => create({initial,ready}));
    } catch { return false; }
  }
  function explorer(start?: string) {
    return create({start});
  }
  return { windows, active, enabled, deactivate, raise, focus, minimize, activateOwner, picker, reveal, explorer,
    clipboard, setClipboard, contextMenu: env.contextMenu };
}
export type FileShellHost = ReturnType<typeof createFileShell>;
