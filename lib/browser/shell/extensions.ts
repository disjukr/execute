import type { ExecuteRegistry, RegistryKey } from "../registry.ts";
import type { MenuItem } from "../launch.ts";
import type { ShellItem } from "./workspace.ts";

type View = RegistryKey["view"];
export interface MenuSelection {
  folder: string;
  items: readonly ShellItem[];
  extended: boolean;
}

export interface MenuHost {
  view: View;
  signal: AbortSignal;
  offer: (items: MenuItem[], respond: (command: number) => void) => void;
}

export type ExtensionProvider = (selection: MenuSelection, signal: AbortSignal, offer: MenuHost["offer"]) => void;

const guid = /^\{[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}\}$/i;
const keyName = /^[^\\/\0]+$/;
const decoder = new TextDecoder("utf-16le");

function suffix(item: ShellItem) {
  const at = item.name.lastIndexOf(".");
  return at < 0 ? "" : item.name.slice(at).toLowerCase();
}

/** Walk only the provider's HKCR view. The guest COM loader, never this
 * lookup, resolves InprocServer32 and opens the actual PE. */
export async function menuHandlers(registry: ExecuteRegistry, view: View,
  selection: MenuSelection, signal: AbortSignal) {
  if (!registry.enumerateKey && !registry.enumerateKeys) return;
  const key = (path: string): RegistryKey => ({hive:"HKEY_CLASSES_ROOT",path,view});
  async function read(path: string, name = "") {
    signal.throwIfAborted();
    if (!registry.readValueChecksKey && !await registry.hasKey(key(path),signal)) return;
    signal.throwIfAborted();
    const v = await registry.readValue(key(path),name,signal);
    if (v?.type !== 1 || v.bytes.length % 2) return;
    const value = decoder.decode(v.bytes).split("\0",1)[0];
    if (keyName.test(value)) return value;
  }

  const {items, folder, extended} = selection;
  const classes = new Set<string>();
  if (!items.length) classes.add("Directory\\Background");
  else {
    if (items.every(item => item.kind === "directory")) {
      classes.add("Directory");
      classes.add("Folder");
    } else if (items.every(item => item.kind === "file")) {
      const ext = suffix(items[0]);
      if (ext && keyName.test(ext) && items.every(item => suffix(item) === ext)) {
        const progID = await read(ext);
        if (progID) classes.add(progID);
        classes.add(ext);
        classes.add("SystemFileAssociations\\"+ext);
        const perceived = await read(ext,"PerceivedType");
        if (perceived) classes.add("SystemFileAssociations\\"+perceived);
      }
      classes.add("*");
    }
    classes.add("AllFilesystemObjects");
  }

  const handlers = new Set<string>();
  let classKey: string | undefined;
  for (const name of classes) {
    signal.throwIfAborted();
    if (!classKey && await registry.hasKey(key(name),signal)) classKey = name;
    const parent = key(name+"\\shellex\\ContextMenuHandlers");
    if (!await registry.hasKey(parent,signal)) continue;
    let index = 0;
    for (;;) {
      signal.throwIfAborted();
      const batch = registry.enumerateKeys
        ? await registry.enumerateKeys(parent,index,32,signal)
        : [await registry.enumerateKey!(parent,index,signal)];
      if (!batch.length || !batch[0]) break;
      for (const child of batch) {
        if (!child || !keyName.test(child.name)) continue;
        const id = guid.test(child.name) ? child.name : await read(parent.path+"\\"+child.name);
        if (id && guid.test(id)) handlers.add(id.toUpperCase());
      }
      index += batch.length;
    }
  }
  signal.throwIfAborted();
  if (!handlers.size) return;
  return [folder,classKey ?? "",extended ? "1" : "0",...handlers,"--",...items.map(item => item.path)];
}

export async function menuHostImage(view: View, assets: string | URL | undefined, signal: AbortSignal) {
  const base = new URL(assets ?? "./execute-runtime/",document.baseURI);
  if (!base.pathname.endsWith("/")) base.pathname += "/";
  const url = new URL(view === 32 ? "i386-shell-menu.exe" : "shell-menu.exe",base);
  const response = await fetch(url,{signal});
  if (!response.ok) throw new Error("Could not load the shell menu host (" + response.status + ")");
  return new Uint8Array(await response.arrayBuffer());
}
