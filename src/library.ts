import type { DesktopShortcut, ExecuteFileSystem, ExecuteFileStat } from "@disjukr/execute";
import { partsOf, unpack } from "./imports";
import { executables, type LinkedFolder, folderStorage, folderStorageLock, listFolder, statFolderEntry,
  readFolderFile, removeStoredFolder, writeFolderFile } from "./folder-storage";

interface Package {
  id: number;
  apps: string[];
  directory?: string; // Previously imported OPFS copy.
  handle?: LinkedFolder;
  labels?: Record<string, string>;
}
export const desktop = "C:\\users\\root\\Desktop";
const root = desktop + "\\Import-";
const folder = (id: number) => root + id + "\\";
const database = new Promise<IDBDatabase>((resolve, reject) => {
  const request = indexedDB.open("wine-preview-attachments", 2);
  request.onupgradeneeded = ({ oldVersion }) => {
    if (oldVersion < 1) {
      request.result.createObjectStore("packages", { keyPath: "id", autoIncrement: true });
      request.result.createObjectStore("files");
    }
    request.result.createObjectStore("contents");
  };
  request.onblocked = () => console.warn("Close older Execute tabs to finish upgrading browser storage.");
  request.onsuccess = () => {
    request.result.onversionchange = () => request.result.close();
    resolve(request.result);
  };
  request.onerror = () => reject(request.error);
});

function result<T>(request: IDBRequest<T>): Promise<T> {
  return new Promise((resolve, reject) => {
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
}
function committed(tx: IDBTransaction): Promise<void> {
  return new Promise((resolve, reject) => {
    tx.oncomplete = () => resolve();
    tx.onabort = () => reject(tx.error ?? Error("Storage transaction aborted."));
  });
}
function storeFiles(tx: IDBTransaction, id: number, files: Map<string, Uint8Array>) {
  const store = tx.objectStore("contents");
  for (const [path, bytes] of files) store.put(bytes, (folder(id) + path).toLowerCase());
}

export async function linkFolder(handle: LinkedFolder) {
  const apps = await executables(handle);
  if (!apps.length) throw Error("The folder contains no EXE files.");
  if (apps.some(path => (folder(Number.MAX_SAFE_INTEGER) + path).length >= 260)) {
    throw Error("The executable path is too long.");
  }
  const db = await database;
  await navigator.locks.request(folderStorageLock, async () => {
    const packages: Package[] = await result(db.transaction("packages").objectStore("packages").getAll());
    let id: number | undefined;
    for (const pkg of packages) {
      if (pkg.handle && await handle.isSameEntry(pkg.handle)) {
        id = pkg.id;
        break;
      }
    }
    const tx = db.transaction("packages", "readwrite");
    const store = tx.objectStore("packages");
    if (id === undefined) store.add({ apps, handle });
    else {
      const current = store.get(id);
      current.onsuccess = () => store.put({ ...current.result, apps, handle });
    }
    await committed(tx);
  });
}

// Version 1 kept the uploaded archive and its surviving shortcuts separately.
export async function restore() {
  const db = await database;
  const ids = await result(db.transaction("files").objectStore("files").getAllKeys());
  for (const id of ids) {
    const file = await result(db.transaction("files").objectStore("files").get(id));
    if (!file) continue;
    let files: Map<string, Uint8Array>;
    try {
      ({ files } = await unpack(file));
    } catch (error) {
      console.error("Could not restore", file.name, error);
      continue;
    }
    const tx = db.transaction(["files", "contents"], "readwrite");
    const originals = tx.objectStore("files");
    const check = originals.getKey(id);
    check.onsuccess = () => {
      if (check.result === undefined) return;
      storeFiles(tx, Number(id), files);
      originals.delete(id);
    };
    await committed(tx);
  }
  // Recover folders left by an interrupted import or last-shortcut deletion.
  await navigator.locks.request(folderStorageLock, async () => {
    const root = await folderStorage();
    const packages: Package[] = await result(db.transaction("packages").objectStore("packages").getAll());
    const referenced = new Set(packages.map(pkg => pkg.directory));
    for await (const name of root.keys()) {
      if (!referenced.has(name)) await removeStoredFolder(root, name);
    }
  });
}

export async function desktopEntries() {
  const packages: Package[] = await result((await database).transaction("packages").objectStore("packages").getAll());
  const shortcuts: DesktopShortcut[] = [];
  const reconnect: LinkedFolder[] = [];
  for (const pkg of packages) {
    if (pkg.handle && await pkg.handle.queryPermission({ mode: "readwrite" }) !== "granted") {
      reconnect.push(pkg.handle);
      continue;
    }
    for (const app of pkg.apps) shortcuts.push({ path: folder(pkg.id) + app, label: pkg.labels?.[app] });
  }
  return { shortcuts, reconnect };
}

function importedPath(path: string) {
  if (!path.toLowerCase().startsWith(root.toLowerCase())) return;
  const match = /^(\d+)\\(.+)$/.exec(path.slice(root.length));
  if (match) return { id: Number(match[1]), app: match[2] };
}

export async function changeShortcut(path: string, label?: string) {
  const item = importedPath(path);
  if (!item) return;
  const tx = (await database).transaction(["packages", "files", "contents"], "readwrite");
  const store = tx.objectStore("packages");
  let removedDirectory: string | undefined;
  const request = store.get(item.id);
  request.onsuccess = () => {
    const pkg: Package = request.result;
    if (!pkg?.apps.includes(item.app)) return;
    if (label !== undefined) pkg.labels = { ...pkg.labels, [item.app]: label };
    else pkg.apps = pkg.apps.filter(app => app !== item.app);
    if (pkg.apps.length) store.put(pkg);
    else {
      removedDirectory = pkg.directory;
      store.delete(pkg.id);
      tx.objectStore("files").delete(pkg.id);
      const prefix = folder(pkg.id).toLowerCase();
      // The next character after a backslash bounds this exact directory prefix.
      const end = prefix.slice(0, -1) + String.fromCharCode("\\".charCodeAt(0) + 1);
      tx.objectStore("contents").delete(IDBKeyRange.bound(prefix, end, false, true));
    }
  };
  await committed(tx);
  if (removedDirectory) await removeStoredFolder(await folderStorage(), removedDirectory);
}

async function packageFor(id: number): Promise<Package | undefined> {
  return result((await database).transaction("packages").objectStore("packages").get(id));
}

async function location(path: string) {
  const match = path.toLowerCase().startsWith(root.toLowerCase()) &&
    /^([1-9]\d*)(?:\\(.+))?$/.exec(path.slice(root.length));
  if (!match) return;
  const pkg = await packageFor(Number(match[1]));
  if (!pkg) return null;
  if (pkg.handle && await pkg.handle.queryPermission({mode:"readwrite"}) !== "granted")
    throw new DOMException("Reconnect this folder to browse its contents.", "NotAllowedError");
  const handle = pkg.handle ?? (pkg.directory ?
    await (await folderStorage()).getDirectoryHandle(pkg.directory) : undefined);
  return {handle, pkg, relative:match[2] ?? ""};
}

function childKeys(path: string) {
  const prefix = path.toLowerCase().replace(/\\?$/, "\\");
  const range = IDBKeyRange.bound(prefix, prefix.slice(0,-1) + "]", true, true);
  return {prefix, range};
}

const desktopPaths = ["C:\\", "C:\\users", "C:\\users\\root", desktop];
async function stat(path: string): Promise<ExecuteFileStat | undefined> {
  const key = path.toLowerCase();
  if (desktopPaths.some(dir => dir.toLowerCase() === key)) return {kind:"directory"};
  const entry = await location(path);
  if (entry === null) return;
  if (entry?.handle) return statFolderEntry(entry.handle, entry.relative);
  if (entry && !entry.relative) return {kind:"directory"};
  const store = (await database).transaction("contents").objectStore("contents");
  // Do not deserialize an archive's file bodies just to enumerate a folder.
  const [exact, child] = await Promise.all([result(store.getKey(key)),result(store.getKey(childKeys(path).range))]);
  if (exact !== undefined) return {kind:"file"};
  if (child !== undefined) return {kind:"directory"};
}

export const fileSystem: ExecuteFileSystem = {
  stat,
  async listDirectory(path) {
    const entry = await location(path);
    if (entry === null) return;
    if (entry?.handle) return listFolder(entry.handle,entry.relative);
    const {prefix,range} = childKeys(path);
    const db = await database;
    const keys = await result(db.transaction("contents").objectStore("contents").getAllKeys(range));
    const names = new Map<string,string>();
    const add = (relative: string) => {
      const name = relative.split("\\",1)[0];
      if (name) names.set(name.toLowerCase(), name);
    };
    for (const key of keys) if (typeof key === "string") add(key.slice(prefix.length));
    const at = desktopPaths.findIndex(dir => dir.toLowerCase() === path.toLowerCase());
    if (at >= 0 && at+1 < desktopPaths.length) add(desktopPaths[at+1].slice(prefix.length));
    if (at === desktopPaths.length-1) {
      const packages: Package[] = await result(db.transaction("packages").objectStore("packages").getAll());
      for (const pkg of packages) {
        if (pkg.handle && await pkg.handle.queryPermission({mode:"readwrite"}) !== "granted") continue;
        add("Import-" + pkg.id);
      }
    }
    if (entry) {
      for (const app of entry.pkg.apps) {
        const full = folder(entry.pkg.id)+app;
        if (full.toLowerCase().startsWith(prefix)) add(full.slice(prefix.length));
      }
    }
    if (names.size || at >= 0 || entry?.relative === "") return [...names.values()];
  },
  async canWriteFile(path) {
    const split = Math.max(3,path.lastIndexOf("\\"));
    const name = path.slice(path.lastIndexOf("\\")+1);
    if (!name || partsOf(name).length !== 1 || (await stat(path))?.kind === "directory") return false;
    if (path.toLowerCase().startsWith(root.toLowerCase()) && await location(path) === null) return false;
    return (await stat(path.slice(0,split)))?.kind === "directory";
  },
  async readFile(path) {
    const item = importedPath(path);
    if (item) {
      const pkg = await packageFor(item.id);
      if (!pkg) return undefined;
      if (pkg.handle) return readFolderFile(pkg.handle, item.app);
      if (pkg.directory) {
        const directory = await (await folderStorage()).getDirectoryHandle(pkg.directory);
        return readFolderFile(directory, item.app);
      }
    }
    return result((await database).transaction("contents").objectStore("contents").get(path.toLowerCase()));
  },
  async writeFile(path, bytes) {
    const item = importedPath(path);
    if (item) {
      const pkg = await packageFor(item.id);
      if (!pkg) throw Error("The imported folder was removed.");
      if (pkg.handle) return writeFolderFile(pkg.handle, item.app, bytes);
      if (pkg.directory) {
        const directory = await (await folderStorage()).getDirectoryHandle(pkg.directory);
        return writeFolderFile(directory, item.app, bytes);
      }
    }
    const tx = (await database).transaction(["packages", "contents"], "readwrite");
    const write = () => tx.objectStore("contents").put(bytes, path.toLowerCase());
    if (item) {
      const check = tx.objectStore("packages").getKey(item.id);
      check.onsuccess = () => check.result === undefined ? tx.abort() : void write();
    } else write();
    await committed(tx);
  },
};
