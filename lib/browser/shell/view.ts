import { createMemo, createSignal, onCleanup } from "solid-js";
import type { GuestFilePickerNotify, GuestFilePickerRequest } from "../file-picker.ts";
import { matchFilter } from "./names.js";
import { FOS } from "./selection.ts";
import type { Place } from "./places.ts";
import { leaf, samePath, ShellError, type ShellItem, type Workspace } from "./workspace.ts";

export type Column = "name" | "date" | "kind" | "size";
type Modifiers = { ctrlKey?: boolean; shiftKey?: boolean };
type History = { stack: string[]; index: number };

export function extension(name: string) {
  const dot = name.lastIndexOf(".");
  return dot > 0 ? name.slice(dot + 1).toLowerCase() : "";
}

export interface FolderOptions {
  workspace: Workspace;
  places: () => readonly Place[];
  request?: GuestFilePickerRequest;
  notify?: GuestFilePickerNotify;
  ko: boolean;
  changed: (selection: ShellItem[], moved?: boolean) => void;
  problem: (error: unknown) => void;
}

export type FolderView = ReturnType<typeof createFolderView>;

/** The same view state is used by a dialog and by each Explorer tab. */
export function createFolderView({workspace, places, request, notify, ko, changed, problem}: FolderOptions) {
  const lookup = createMemo(() => new Map(places().map(place => [place.path.toLowerCase(),place])));
  const place = (path: string) => lookup().get(path.toLowerCase());
  const label = (path: string) => place(path)?.title ?? (path.length === 3
    ? (ko ? "로컬 디스크" : "Local Disk") + " (" + path.slice(0,2) + ")" : leaf(path));
  const displayName = (item: ShellItem) => item.kind === "directory" ? label(item.path) : item.name;
  const multiple = !request || request.mode === "open" && !!(request.options & FOS.allowMultiSelect);
  const folders = !!(request && request.options & FOS.pickFolders);
  const [folder, setFolder] = createSignal("");
  const [entries, setEntries] = createSignal<ShellItem[]>([]);
  const [history, setHistory] = createSignal<History>({stack:[], index:-1});
  const [busy, setBusy] = createSignal(true);
  const [filterIndex, setFilterIndex] = createSignal(request?.filterIndex ?? 0);
  const [pattern, setPattern] = createSignal("");
  const [search, setSearch] = createSignal("");
  const [hidden, setHidden] = createSignal(!!(request && request.options & FOS.forceShowHidden));
  const [sort, setSort] = createSignal<{column: Column; descending: boolean}>({column:"name",descending:false});
  const [selected, setSelected] = createSignal<ReadonlySet<string>>(new Set());
  const [cursor, setCursor] = createSignal("");
  const [layout, setLayout] = createSignal<"details" | "icons">("details");
  const [editing, setEditing] = createSignal<ShellItem | "new" | undefined>(undefined);
  let anchor = "";
  let load: AbortController | undefined, watch: AbortController | undefined, pending = 0;
  let closed = false;
  const collator = new Intl.Collator(ko ? "ko" : "en", {numeric:true, sensitivity:"base"});
  const rows = createMemo(() => {
    const {column, descending} = sort();
    const filter = pattern() || request?.filters[filterIndex()-1]?.pattern;
    const query = search().trim().toLowerCase();
    const showHidden = hidden();
    const visible = entries().filter(item => {
      if (!showHidden && ((item.attributes ?? 0) & 2)) return false;
      if (item.kind === "file" && (folders || filter && !matchFilter(item.name, filter))) return false;
      if (!query) return true;
      return /[*?]/.test(query) ? matchFilter(item.name, query) :
        item.name.toLowerCase().includes(query) || displayName(item).toLowerCase().includes(query);
    });
    return visible.sort((a, b) => {
      if (a.kind !== b.kind) return a.kind === "directory" ? -1 : 1;
      const order = column === "date" ? Number((a.lastWriteTime ?? 0n) - (b.lastWriteTime ?? 0n))
        : column === "size" ? (a.size ?? 0) - (b.size ?? 0)
        : column === "kind" ? collator.compare(extension(a.name), extension(b.name)) : 0;
      return (order || collator.compare(displayName(a), displayName(b))) * (descending ? -1 : 1);
    });
  });
  const selection = createMemo(() => {
    const ids = selected();
    return rows().filter(item => ids.has(item.path));
  });

  function choose(items: ShellItem[], next?: string, moved?: boolean) {
    setSelected(new Set(items.map(item => item.path)));
    setCursor(next ?? items[0]?.path ?? "");
    changed(items, moved);
  }
  function clear() {
    anchor = "";
    choose([]);
  }
  function select(item: ShellItem, keys: Modifiers = {}) {
    const list = rows();
    if (multiple && keys.shiftKey && anchor) {
      const a = list.findIndex(entry => entry.path === anchor), b = list.indexOf(item);
      if (a >= 0 && b >= 0) {
        const low = Math.min(a,b), high = Math.max(a,b), old = selected();
        choose(list.filter((entry, i) => (i >= low && i <= high) || (keys.ctrlKey && old.has(entry.path))), item.path);
        return;
      }
    }
    anchor = item.path;
    if (multiple && keys.ctrlKey) {
      const old = selected();
      choose(list.filter(entry => old.has(entry.path) !== (entry.path === item.path)), item.path);
    } else choose([item]);
  }
  function selectAll() {
    if (multiple) choose(rows());
  }
  function stopWatching() {
    watch?.abort();
    watch = undefined;
    cancelAnimationFrame(pending);
    pending = 0;
  }
  async function observe(path: string) {
    stopWatching();
    if (!workspace.fs.watchDirectory) return;
    watch = new AbortController();
    const signal = watch.signal;
    try {
      const events = await workspace.fs.watchDirectory(path, {signal});
      for await (const _ of events) {
        if (signal.aborted) break;
        pending ||= requestAnimationFrame(() => {
          pending = 0;
          if (!signal.aborted && !busy() && !editing() && folder() === path) void refresh();
        });
      }
    } catch {
      // A provider may support reads without a change notification channel.
      // The Refresh command is always available.
    }
  }
  async function navigate(value: string, options: {
    index?: number; select?: readonly string[]; edit?: boolean; refresh?: boolean;
  } = {}) {
    if (closed) return false;
    load?.abort();
    load = new AbortController();
    const {signal} = load;
    setBusy(true);
    try {
      const next = workspace.path(value, folder() || undefined);
      const moving = !samePath(next, folder());
      if (moving && notify) {
        const decision = await notify({type:"folderChanging",path:next});
        if (signal.aborted || decision === "refuse" || decision === "close") return false;
      }
      const items = await workspace.list(next,signal);
      if (signal.aborted) return false;
      const wanted = options.select ?? (moving ? [] : Array.from(selected()));
      const ids = new Set(wanted.map(path => path.toLowerCase()));
      const found = items.filter(item => ids.has(item.path.toLowerCase()));
      if (options.select && ids.size !== found.length) throw new ShellError("missing");
      if (options.index !== undefined) setHistory(old => ({...old, index:options.index!}));
      else if (moving) setHistory(old => ({
        stack: [...old.stack.slice(0,old.index+1),next], index:old.index+1,
      }));
      if (moving || options.select) {
        setSearch("");
        setPattern("");
        if (options.select && found.some(item => (item.attributes ?? 0) & 2)) setHidden(true);
      }
      setFolder(next);
      setEntries(items);
      if (moving && notify) {
        await notify({type:"folderChange",path:next});
        if (signal.aborted) return false;
      }
      setEditing(options.edit && found.length === 1 ? found[0] : undefined);
      if (moving || options.select || found.length !== ids.size) {
        anchor = found[0]?.path ?? "";
        choose(found, anchor, moving);
      }
      if (moving) void observe(next);
      return true;
    } catch (error) {
      if (!signal.aborted) problem(error);
      return false;
    } finally {
      if (!signal.aborted) setBusy(false);
    }
  }
  function refresh() {
    if (folder()) return navigate(folder(), {refresh:true});
  }
  function travel(index: number) {
    const target = history().stack[index];
    if (target) return navigate(target, {index});
  }
  function up() {
    const path = folder() && workspace.up(folder());
    if (path) return navigate(path, {select:[folder()]});
  }
  function searchFor(value: string) {
    setSearch(value);
    clear();
  }
  function changeFilter(index: number, mask = "") {
    setFilterIndex(index);
    setPattern(mask);
    clear();
  }
  function orderBy(column: Column) {
    setSort(old => ({column, descending: old.column === column ? !old.descending : column === "date" || column === "size"}));
  }
  function editable(item?: ShellItem) {
    return item && !!(item.kind === "file" ? workspace.fs.moveFile : workspace.fs.moveDirectory);
  }
  function newName() {
    const base = ko ? "새 폴더" : "New folder";
    const names = new Set(entries().map(entry => entry.name.toLowerCase()));
    let name = base;
    for (let i = 2; names.has(name.toLowerCase()); ++i) name = base + " (" + i + ")";
    return name;
  }
  let committing = false;
  async function finishEdit(name?: string) {
    if (committing) return;
    const item = editing();
    if (!item) return;
    if (name === undefined || (item !== "new" && name === item.name)) {
      setEditing(undefined);
      return;
    }
    committing = true;
    try {
      const path = item === "new" ? await workspace.create(folder(), name) : await workspace.rename(item, name);
      setEditing(undefined);
      if (!closed && samePath(workspace.up(path) ?? "", folder())) await navigate(folder(), {select:[path]});
    } catch (error) {
      if (!closed) problem(error);
    } finally { committing = false; }
  }

  onCleanup(() => {
    closed = true;
    load?.abort();
    stopWatching();
  });

  return {
    workspace, folder, entries, rows, history, busy, navigate, refresh, travel, up,
    places, place, label, displayName, title: () => folder() ? label(folder()) : "",
    sort, orderBy, search, searchFor, hidden, toggleHidden() { setHidden(value => !value); clear(); },
    filterIndex, changeFilter, layout, setLayout, folders, multiple,
    select, selected, selection, selectAll, clear, cursor, setCursor,
    editing, editable, newName, finishEdit,
    edit(item: ShellItem | "new") {
      if (item === "new" ? workspace.fs.createDirectory : editable(item)) setEditing(item);
    },
  };
}
