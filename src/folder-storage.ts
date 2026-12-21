import { partsOf } from "./imports";

const namespace = "execute-folders";
export const folderStorageLock = namespace;

export async function removeStoredFolder(root: FileSystemDirectoryHandle, name: string) {
  try {
    await root.removeEntry(name, { recursive: true });
  } catch (error) {
    if (!(error instanceof DOMException && error.name === "NotFoundError")) throw error;
  }
}

export async function folderStorage() {
  const root = await navigator.storage.getDirectory();
  return root.getDirectoryHandle(namespace, { create: true });
}

export interface LinkedFolder extends FileSystemDirectoryHandle {
  queryPermission(options: { mode: "readwrite" }): Promise<PermissionState>;
  requestPermission(options: { mode: "readwrite" }): Promise<PermissionState>;
}

export const directoryPicker = (window as Window & {
  showDirectoryPicker?: (options: { mode: "readwrite" }) => Promise<LinkedFolder>;
}).showDirectoryPicker?.bind(window);

export async function executables(directory: FileSystemDirectoryHandle, prefix = ""): Promise<string[]> {
  const apps: string[] = [];
  const names = new Set<string>();
  for await (const entry of directory.values()) {
    const name = entry.name;
    if (name.includes("\\")) throw Error("Invalid Windows file name: " + name);
    partsOf(name);
    const key = name.toLowerCase();
    if (names.has(key)) throw Error("Paths differ only by case: " + prefix + name);
    names.add(key);
    const path = prefix + name;
    if (entry.kind === "directory") {
      const children = await executables(await directory.getDirectoryHandle(name), path + "\\");
      for (const child of children) apps.push(child);
    } else if (/\.exe$/i.test(name)) apps.push(path);
  }
  return apps;
}

function missing(error: unknown) {
  return error instanceof DOMException && error.name === "NotFoundError";
}

function wrongKind(error: unknown) {
  return error instanceof DOMException && error.name === "TypeMismatchError";
}

// Guest paths are case-insensitive even on case-sensitive host volumes.
async function actualName(directory: FileSystemDirectoryHandle, name: string) {
  const key = name.toLowerCase();
  for await (const candidate of directory.keys()) {
    if (candidate.toLowerCase() === key) return candidate;
  }
  return undefined;
}

async function descend(directory: FileSystemDirectoryHandle, parts: string[]) {
  for (const part of parts) {
    try {
      directory = await directory.getDirectoryHandle(part);
    } catch (error) {
      if (!missing(error)) throw error;
      directory = await directory.getDirectoryHandle((await actualName(directory, part)) ?? part);
    }
  }
  return directory;
}

export async function listFolder(directory: FileSystemDirectoryHandle, path: string) {
  try {
    const handle = await descend(directory, path ? partsOf(path) : []);
    const result = [];
    for await (const name of handle.keys()) {
      try { if (partsOf(name).length === 1) result.push(name); } catch { /* Not a DOS name. */ }
    }
    return result;
  } catch (error) {
    if (missing(error) || wrongKind(error)) return;
    throw error;
  }
}

export async function statFolderEntry(directory: FileSystemDirectoryHandle, path: string) {
  if (!path) return {kind:"directory" as const};
  try {
    const file = await readFolderFile(directory,path);
    if (file) return {kind:"file" as const, size:file.size,
      lastWriteTime:(11644473600000n + BigInt(file.lastModified))*10000n};
  } catch (error) {
    if (!wrongKind(error)) throw error;
    // A parent component might have been a file. Verify the whole chain.
  }
  try {
    await descend(directory,partsOf(path));
    return {kind:"directory" as const};
  } catch (error) {
    if (!missing(error) && !wrongKind(error) && !(error instanceof TypeError)) throw error;
  }
}

function fileHandle(directory: FileSystemDirectoryHandle, path: string, create: true): Promise<FileSystemFileHandle>;
function fileHandle(directory: FileSystemDirectoryHandle, path: string, create: false): Promise<FileSystemFileHandle | undefined>;
async function fileHandle(base: FileSystemDirectoryHandle, path: string, create: boolean) {
  const parts = partsOf(path);
  const name = parts.pop()!;
  const directory = await descend(base, parts);
  try {
    return await directory.getFileHandle(name);
  } catch (error) {
    if (missing(error)) {
      return directory.getFileHandle((await actualName(directory, name)) ?? name, { create });
    }
    if (!create && error instanceof TypeError && (await actualName(directory, name)) === undefined) {
      // Chromium can reject a DLL name before checking that it exists.
      // A confirmed miss should let the loader continue to its bundled DLL.
      // If the entry exists, preserve the browser error rather than bypassing it.
      return undefined;
    }
    throw error;
  }
}

export async function readFolderFile(directory: FileSystemDirectoryHandle, path: string) {
  try {
    return await (await fileHandle(directory, path, false))?.getFile();
  } catch (error) {
    if (error instanceof DOMException && error.name === "NotFoundError") return undefined;
    throw error;
  }
}

export async function writeFolderFile(directory: FileSystemDirectoryHandle, path: string, contents: Uint8Array) {
  const handle = await fileHandle(directory, path, true);
  const writable = await handle.createWritable();
  try {
    await writable.write(new Uint8Array(contents));
    await writable.close();
  } catch (error) {
    await writable.abort().catch(() => {});
    throw error;
  }
}
