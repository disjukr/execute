import type { ExecuteFileStat, ExecuteFileSystem } from "../file-system.ts";
import { windowsPath } from "../windows-path.ts";
import type { ExecuteShellIcons } from "./stock-icons.ts";
import { validLeaf } from "./names.js";

export interface ExecuteFileShell {
  /** Restrict both Explorer and the built-in picker to this guest subtree.
   * This does not change the filesystem permissions of running programs. */
  root?: string;
  /** Starting location when an application has no usable suggestion. */
  initialFolder?: string;
  /** Optional shell artwork for this desktop. Missing icons use the built-in drawings. */
  icons?: ExecuteShellIcons;
  /** Run registered in-process IContextMenu extensions in a guest of this
   * bitness when a context menu is requested. Opt in for trusted guest
   * installations. Extensions share the application's providers. */
  contextMenuHandlers?: 32 | 64;
  /** Open a document in its guest application. Resolve false for unhandled files. */
  openFile?: (path: string) => boolean | Promise<boolean>;
}

export type ShellItem = ExecuteFileStat & { path: string; name: string };
export const leaf = (path: string) => path.length === 3 ? path : path.slice(path.lastIndexOf("\\") + 1);
export const parent = (path: string) => path.slice(0, Math.max(path.lastIndexOf("\\"), 3));
export const samePath = (a: string, b: string) => a.toLowerCase() === b.toLowerCase();

export function within(folder: string, path: string) {
  const base = folder.toLowerCase();
  return samePath(folder, path) || path.toLowerCase().startsWith(base.endsWith("\\") ? base : base + "\\");
}

export type ShellProblem = "invalid" | "outside" | "missing" | "notFolder" | "denied" | "exists" |
  "notEmpty" | "chooseFile" | "chooseFolder" | "fileType" | "unassociated" | "unavailable" | "differentFolders";

export class ShellError extends Error {
  code: ShellProblem;
  constructor(code: ShellProblem) {
    super(code);
    this.code = code;
  }
}

function canonical(value: string, directory?: string) {
  let path: string;
  try { path = windowsPath(value, directory); } catch { throw new ShellError("invalid"); }
  if (path.length > 3 && !path.slice(3).split("\\").every(validLeaf)) throw new ShellError("invalid");
  return path;
}

export type BrowseFileSystem = ExecuteFileSystem & Required<Pick<ExecuteFileSystem, "listDirectory" | "stat">>;

export function canBrowse(fs: ExecuteFileSystem): fs is BrowseFileSystem {
  return typeof fs.listDirectory === "function" && typeof fs.stat === "function";
}

/** Paths crossing the view boundary are absolute guest paths. Resolve links
 * before even statting an item so a scoped shell cannot inspect a target
 * outside its workspace. Providers still enforce their own access policy. */
export class Workspace {
  readonly fs: BrowseFileSystem;
  readonly root?: string;
  readonly initial?: string;

  constructor(fs: BrowseFileSystem, options?: ExecuteFileShell, pickerRoot?: string) {
    this.fs = fs;
    this.initial = options?.initialFolder;
    this.root = options?.root ? canonical(options.root) : undefined;
    if (pickerRoot) {
      const folder = canonical(pickerRoot);
      if (!this.root || within(this.root, folder)) this.root = folder;
      else if (!within(folder, this.root)) throw new ShellError("outside");
    }
  }

  path(value: string, directory?: string) {
    const path = canonical(value, directory);
    if (this.root && !within(this.root, path)) throw new ShellError("outside");
    if (this.fs.resolveFileLink) {
      const target = canonical(this.fs.resolveFileLink(path));
      if (this.root && !within(this.root, target)) throw new ShellError("outside");
    }
    return path;
  }

  child(folder: string, name: string) {
    if (!validLeaf(name)) throw new ShellError("invalid");
    return this.path(name, folder);
  }

  async item(value: string): Promise<ShellItem | undefined> {
    const path = this.path(value);
    const stat = await this.fs.stat(path);
    if (stat) return { ...stat, name: leaf(path), path };
  }

  up(path: string) {
    if (path.length === 3 || (this.root && samePath(this.root, path))) return;
    return this.path(parent(path));
  }

  ancestors(path: string) {
    const chain = [];
    for (let at: string | undefined = this.path(path); at; at = this.up(at)) chain.unshift(at);
    return chain;
  }

  async roots() {
    if (this.root) return [this.root];
    const drives = await Promise.all(Array.from("ABCDEFGHIJKLMNOPQRSTUVWXYZ", async drive => {
      const path = drive + ":\\";
      try { if ((await this.item(path))?.kind === "directory") return path; } catch { /* unavailable */ }
    }));
    return drives.filter((v): v is string => !!v);
  }

  async start(suggestion?: string) {
    for (const path of [suggestion, this.initial, this.root ?? "C:\\"]) {
      if (!path) continue;
      try {
        const entry = await this.item(path);
        if (entry?.kind === "directory") return entry.path;
      } catch { /* A caller-suggested folder may be outside the authorized view. */ }
    }
    if (!this.root) {
      const [first] = await this.roots();
      if (first) return first;
    }
    throw new ShellError("notFolder");
  }

  async list(value: string, signal: AbortSignal) {
    const folder = this.path(value);
    signal.throwIfAborted();
    const names = await this.fs.listDirectory(folder);
    if (!names) throw new ShellError("notFolder");
    signal.throwIfAborted();
    const seen = new Set<string>();
    const entries = await Promise.all(names.map(async name => {
      if (!validLeaf(name) || seen.has(name.toLowerCase())) return;
      seen.add(name.toLowerCase());
      try {
        return await this.item(this.child(folder, name));
      } catch {
        // Ignore inaccessible, broken or concurrently removed children.
        // Never convert an unverified name into a selectable file.
        return;
      }
    }));
    signal.throwIfAborted();
    return entries.filter((item): item is ShellItem => !!item);
  }

  async create(folder: string, name: string) {
    const path = this.child(folder, name);
    const result = await this.fs.createDirectory?.(path);
    if (result !== "created") throw new ShellError(result === "exists" ? "exists" : "denied");
    return path;
  }

  async rename(entry: ShellItem, name: string) {
    const source = this.path(entry.path);
    if (!this.up(source)) throw new ShellError("denied");
    const path = this.child(parent(source), name);
    if (source === path) return source;
    const result = entry.kind === "directory"
      ? await this.fs.moveDirectory?.(source, path)
      : await this.fs.moveFile?.(source, path, false);
    if (result !== "moved") throw new ShellError(result === "exists" ? "exists" : "denied");
    return path;
  }

  async remove(entry: ShellItem) {
    const path = this.path(entry.path);
    if (!this.up(path)) throw new ShellError("denied");
    if (entry.kind === "directory") {
      const result = await this.fs.removeDirectory?.(path);
      if (result !== "removed") throw new ShellError(result === "notEmpty" ? "notEmpty" : "denied");
    } else if (await this.fs.deleteFile?.(path) !== "deleted") throw new ShellError("denied");
  }
}
