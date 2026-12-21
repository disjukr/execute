import { windowsPath } from "./windows-path.ts";
import { memoryDirectoryWatch } from "./memory-directory-watch.ts";

export type FileContents = Blob | Uint8Array;

export interface ExecuteFileReveal {
  /** Absolute guest Windows folder path. */
  folder: string;
  /** Absolute guest Windows paths of direct children to select. */
  items: readonly string[];
  /** Request editing the name of the one selected item. */
  edit: boolean;
}

export interface ExecuteFileStat {
  kind: "file" | "directory";
  /** Windows attributes, when provided. The directory bit follows kind. */
  attributes?: number;
  /** The backing filesystem marks this entry FILE_ATTRIBUTE_TEMPORARY. */
  temporary?: boolean;
  /** Byte size, if available without reading the file. Directory sizes are zero. */
  size?: number;
  /** Number of directory entries for this file; defaults to one. */
  hardLinkCount?: number;
  /** Optional unsigned 32-bit filesystem serial for this path. Providers
   * that omit it get a synthetic volume identity scoped to the adapter. */
  volumeSerialNumber?: number;
  /** Windows FILETIME values in 100 ns since 1601. Unavailable times read as zero. */
  creationTime?: bigint;
  lastAccessTime?: bigint;
  lastWriteTime?: bigint;
  /** Effective Windows security zone for this file, including saved origin.
   * Omit the field when the provider cannot determine the zone. */
  securityZone?: 0 | 1 | 2 | 3 | 4;
  /** Optional media type of this guest drive root, not the host's mount type. */
  driveType?: "removable" | "fixed" | "network" | "optical" | "ramdisk";
}

export type ExecuteFileTimes = Pick<ExecuteFileStat,"creationTime"|"lastAccessTime"|"lastWriteTime">;
type ExecuteMetadataResult = "updated" | "missing" | "denied";

/** A provider may emit rescan instead of an incomplete or ambiguous delta. */
export type ExecuteDirectoryWatchEvent =
  | { kind: "rescan" }
  | { kind: "added" | "removed"; path: string; entryKind?: "file" | "directory" }
  /** Optional Win32 FILE_NOTIFY_CHANGE_* mask for a known set of changes. */
  | { kind: "changed"; path: string; entryKind?: "file" | "directory"; changes?: number }
  | { kind: "renamed"; from: string; to: string; entryKind?: "file" | "directory" };

export interface ExecuteDirectoryWatchOptions {
  signal: AbortSignal;
  recursive?: true;
}

export interface ExecuteFileSystem {
  /** Inspect an absolute guest Windows path. Return undefined if absent.
   * With driveType, the requested path is a drive root; omit the field when
   * its type is unknown. Reject on permission failure instead of reporting absence. */
  stat?(path: string, fields?: { temporary?: true; driveType?: true; securityZone?: true; volumeSerialNumber?: true }): ExecuteFileStat | undefined | Promise<ExecuteFileStat | undefined>;
  /** List immediate leaf names in an absolute guest directory, without dot entries.
   * Return undefined for a missing path or a non-directory, and reject access failures. */
  listDirectory?(path: string): string[] | undefined | Promise<string[] | undefined>;
  /** Verify read access and return the current byte length without fetching contents.
   * Used for metadata, shared reads, and large read-only opens when readRange is available.
   * Return undefined for a missing file and reject access failures, just like readFile. */
  probeRead?(path: string): number | undefined | Promise<number | undefined>;
  /** Read up to count bytes at offset into a new transferable buffer.
   * The caller takes ownership. Return undefined for a missing file and
   * a short buffer at EOF. Never return a view of a cached backing store. */
  readRange?(path: string, offset: number, count: number): ArrayBuffer | undefined | Promise<ArrayBuffer | undefined>;
  /** Read an absolute Windows path. Return undefined when it does not exist. */
  readFile(
    path: string,
  ): FileContents | undefined | Promise<FileContents | undefined>;
  /** Replace the entire file. Resolve after the new contents are available to readers. */
  writeFile?(path: string, contents: Uint8Array): void | Promise<void>;
  /** Verify a Save As target without creating a test file or changing its bytes. */
  canWriteFile?(path: string): boolean | Promise<boolean>;
  /** Update metadata only inside the adapter's writable guest namespace. */
  setFileTimes?(path: string, times: ExecuteFileTimes): ExecuteMetadataResult | Promise<ExecuteMetadataResult>;
  setFileAttributes?(path: string, attributes: number): ExecuteMetadataResult | Promise<ExecuteMetadataResult>;
  /** Delete one file in this guest namespace. Directories must be rejected. */
  deleteFile?(path: string): "deleted" | "missing" | "denied" | Promise<"deleted" | "missing" | "denied">;
  /** Atomically rename one regular file on the same guest volume. */
  moveFile?(source: string, destination: string, replaceExisting: boolean):
    ExecuteMoveFileResult | Promise<ExecuteMoveFileResult>;
  /** Move a directory and all descendants atomically without replacing an existing entry. */
  moveDirectory?(source: string, destination: string): ExecuteMoveFileResult | Promise<ExecuteMoveFileResult>;
  /** Copy one regular file. Never overwrite a concurrently created destination. */
  copyFile?(source: string, destination: string): ExecuteMoveFileResult | Promise<ExecuteMoveFileResult>;
  /** Create a file link inside the guest volume. Relative targets use the link's directory. */
  createFileLink?(path: string, target: string): "created" | "exists" | "missingParent" | "denied";
  /** Add a directory entry for the same regular file on the same guest volume. */
  createHardLink?(path: string, existing: string): ExecuteHardLinkResult | Promise<ExecuteHardLinkResult>;
  /** Stable per-adapter identity for a regular file, shared by its hard links.
   * Do not resolve symbolic links. IDs are never reused during this adapter's lifetime. */
  fileIdentity?(path: string): number | undefined;
  /** Resolve a file link before opening it, so sharing and writes use the target identity. */
  resolveFileLink?(path: string): string;
  /** Create one directory atomically. Its parent must already exist. */
  createDirectory?(path: string): "created" | "exists" | "missingParent" |
    Promise<"created" | "exists" | "missingParent">;
  /** Atomically remove an empty guest directory. */
  removeDirectory?(path: string): ExecuteRemoveDirectoryResult | Promise<ExecuteRemoveDirectoryResult>;
  /** Byte counts for the volume containing an existing guest directory.
   * available and total reflect caller quotas; free counts all free bytes. */
  diskSpace?(directory: string): Promise<{available: bigint; total: bigint; free: bigint} | undefined> |
    {available: bigint; total: bigint; free: bigint} | undefined;
  /** Watch a guest directory. Resolve only once the watch and its initial
   * baseline are installed; reject rather than advertising a partial recursive
   * watch. Paths in events are absolute guest Windows paths. Only report
   * renamed when both endpoints are known from the provider. Stop on abort
   * or iterator return. */
  watchDirectory?(absolutePath: string, options: ExecuteDirectoryWatchOptions):
    Promise<AsyncIterable<ExecuteDirectoryWatchEvent>>;
  /** Reveal the existing items in this workspace's file pane. Return true only
   * after actually opening the folder and selecting the requested items.
   * Never launch a native host file manager to fulfill this request. */
  revealFiles?(request: ExecuteFileReveal): boolean | Promise<boolean>;
}

type ExecuteMoveFileResult = "moved" | "missing" | "missingParent" | "exists" | "notSameDevice" | "denied";
type ExecuteHardLinkResult = "created" | "missing" | "missingParent" | "exists" | "notSameDevice" | "denied";
type ExecuteRemoveDirectoryResult = "removed" | "missing" | "notEmpty" | "notDirectory" | "denied";

export function memoryFileSystem(initial: Record<string, FileContents> = {},
                                 options: {
                                   watchChanges?: boolean;
                                   trackTimes?: boolean;
                                   /** Shared byte quota for file contents across all drive letters.
                                    * Hard links count once. Omit to leave space queries unsupported. */
                                   capacity?: number;
                                 } = {}) {
  const watches=options.watchChanges ? memoryDirectoryWatch() : undefined;
  const {capacity}=options;
  if (capacity!==undefined && (!Number.isSafeInteger(capacity) || capacity<0))
    throw RangeError("File system capacity must be a nonnegative safe integer");
  let used=0;
  const size=(value:FileContents)=>value instanceof Blob ? value.size : value.length;
  type Metadata = ExecuteFileTimes & {attributes?: number; temporary?: boolean};
  type StoredFile = {id: number; contents: FileContents; fields: Metadata; links: number};
  const files = new Map<string, StoredFile>();
  let nextId=1;
  const links = new Map<string, string>();
  const directories = new Set<string>();
  const entryNames = new Map<string, string>();
  const directoryMetadata = new Map<string,Metadata>();
  const key = (path: string) => windowsPath(path).toLowerCase();
  const leaf = (path: string) => windowsPath(path).split("\\").at(-1)!;
  function resolveFileLink(path: string) {
    let name=key(path);
    if (!links.has(name)) return windowsPath(path);
    const seen=new Set<string>();
    while (links.has(name)) {
      if (seen.has(name) || seen.size>=32) throw Error("Unresolvable guest file link");
      seen.add(name);
      const parent=name.slice(0,Math.max(3,name.lastIndexOf("\\")));
      name=windowsPath(links.get(name)!,parent).toLowerCase();
    }
    return windowsPath(name);
  }
  function store(path: string, contents: FileContents) {
    const resolved = resolveFileLink(path);
    const name = key(resolved);
    if (name.length === 3 || directories.has(name)) throw Error("Path is a directory");
    for (let i = 3; i < name.length; i++) {
      if (name[i] === "\\" && (files.has(name.slice(0, i)) || links.has(name.slice(0, i))))
        throw Error("Parent is a file");
    }
    const file=files.get(name);
    if (capacity!==undefined) {
      // Check before creating ancestors or publishing any notifications.
      const other=used-(file ? size(file.contents) : 0);
      if (size(contents)>capacity-other)
        throw new DOMException("Guest file system is full","QuotaExceededError");
      used=other+size(contents);
    }
    directories.add(name.slice(0, 3));
    let parent = name.slice(0, 2);
    for (const component of resolved.slice(3).split("\\").slice(0, -1)) {
      parent += "\\" + component.toLowerCase();
      if (!directories.has(parent)) {
        directories.add(parent);
        entryNames.set(parent, component);
        watches?.publish({kind:"added",path:windowsPath(parent),entryKind:"directory"});
      }
    }
    const now=options.trackTimes ? (11644473600000n+BigInt(Date.now()))*10000n : undefined;
    if (file) {
      watches?.publish({kind:"changed",path:resolved,entryKind:"file",
        changes:size(contents)===size(file.contents) ? 0x10 : 0x18});
      file.contents=contents;
      if (now!==undefined) file.fields.lastWriteTime=now;
    }
    else {
      const fields=now===undefined ? {} : {creationTime:now,lastAccessTime:now,lastWriteTime:now};
      files.set(name,{id:nextId++,contents,fields,links:1});
      entryNames.set(name, leaf(resolved));
      watches?.publish({kind:"added",path:resolved,entryKind:"file"});
    }
  }
  function unlink(name: string) {
    if (links.delete(name)) {
      entryNames.delete(name);
      return true;
    }
    const file=files.get(name);
    if (!file) return false;
    files.delete(name);
    entryNames.delete(name);
    if (!--file.links && capacity!==undefined) used-=size(file.contents);
    return true;
  }
  for (const [path, contents] of Object.entries(initial)) store(path, contents);
  return {
    resolveFileLink,
    ...(capacity!==undefined && {diskSpace(directory:string) {
      if (!directories.has(key(directory))) return;
      const free=BigInt(capacity-used);
      return {available:free,free,total:BigInt(capacity)};
    }}),
    ...(watches && {async watchDirectory(path:string, options: ExecuteDirectoryWatchOptions) {
      if (!directories.has(key(path))) throw Error("Missing directory");
      return watches.subscribe(path,options);
    }}),
    fileIdentity(path: string) {
      return files.get(key(path))?.id;
    },
    createHardLink(path: string, existing: string): ExecuteHardLinkResult {
      const name=key(path), target=key(existing);
      if (name[0]!==target[0]) return "notSameDevice";
      if (directories.has(name) || files.has(name) || links.has(name)) return "exists";
      if (directories.has(target) || links.has(target)) return "denied";
      const file=files.get(target);
      if (!file) return "missing";
      const parent=name.slice(0,Math.max(3,name.lastIndexOf("\\")));
      if (!directories.has(parent)) return "missingParent";
      files.set(name,file);
      entryNames.set(name, leaf(path));
      ++file.links;
      watches?.publish({kind:"added",path:windowsPath(path),entryKind:"file"});
      return "created";
    },
    createFileLink(path: string, target: string): "created" | "exists" | "missingParent" | "denied" {
      const name=key(path);
      if (directories.has(name) || files.has(name) || links.has(name)) return "exists";
      const parent=name.slice(0,Math.max(3,name.lastIndexOf("\\")));
      if (!directories.has(parent)) return "missingParent";
      if (!target || !windowsPath(target,parent).startsWith(name[0].toUpperCase()+":")) return "denied";
      links.set(name,target);
      entryNames.set(name, leaf(path));
      watches?.publish({kind:"added",path:windowsPath(path),entryKind:"file"});
      return "created";
    },
    stat(path: string, fields?: {temporary?: true; driveType?: true; securityZone?: true}): ExecuteFileStat | undefined {
      const name = key(resolveFileLink(path)), file = files.get(name);
      if (file) return {kind: "file", size: file.contents instanceof Blob ? file.contents.size : file.contents.length,
        ...file.fields, ...(file.links>1 ? {hardLinkCount:file.links} : {})};
      if (directories.has(name)) return {kind: "directory", ...directoryMetadata.get(name),
        ...(fields?.driveType && name.length===3 && {driveType:"ramdisk" as const})};
    },
    listDirectory(path: string): string[] | undefined {
      const name = key(path);
      if (!directories.has(name)) return;
      const prefix = name.endsWith("\\") ? name : name + "\\";
      const children: string[] = [];
      for (const [entry, child] of entryNames) {
        if (entry.startsWith(prefix) && !entry.includes("\\", prefix.length)) children.push(child);
      }
      return children;
    },
    setFileTimes(path: string, times: ExecuteFileTimes): ExecuteMetadataResult {
      const name=key(path);
      const file=files.get(name);
      if (!file) return "missing";
      Object.assign(file.fields,times);
      const changes=(times.lastWriteTime!==undefined ? 0x10 : 0) |
        (times.lastAccessTime!==undefined ? 0x20 : 0) | (times.creationTime!==undefined ? 0x40 : 0);
      if (changes) watches?.publish({kind:"changed",path:windowsPath(path),entryKind:"file",changes});
      return "updated";
    },
    setFileAttributes(path: string, attributes: number): ExecuteMetadataResult {
      const name=key(path);
      if (links.has(name)) return "denied";
      const fields={attributes,temporary:!!(attributes & 0x100)};
      const file=files.get(name);
      if (file) Object.assign(file.fields,fields);
      else if (directories.has(name)) directoryMetadata.set(name,{...directoryMetadata.get(name),...fields});
      else return "missing";
      watches?.publish({kind:"changed",path:windowsPath(path),entryKind:file?"file":"directory",changes:4});
      return "updated";
    },
    createDirectory(path: string): "created" | "exists" | "missingParent" {
      const name = key(path);
      if (directories.has(name) || files.has(name) || links.has(name)) return "exists";
      const parent = name.slice(0, Math.max(3, name.lastIndexOf("\\")));
      if (!directories.has(parent)) return "missingParent";
      directories.add(name);
      entryNames.set(name, leaf(path));
      watches?.publish({kind:"added",path:windowsPath(path),entryKind:"directory"});
      return "created";
    },
    removeDirectory(path: string): ExecuteRemoveDirectoryResult {
      const name=key(path);
      if (name.length===3) return "denied";
      if (files.has(name) || links.has(name)) return "notDirectory";
      if (!directories.has(name)) return "missing";
      const prefix=name+"\\";
      for (const entry of directories) if (entry.startsWith(prefix)) return "notEmpty";
      for (const entry of files.keys()) if (entry.startsWith(prefix)) return "notEmpty";
      for (const entry of links.keys()) if (entry.startsWith(prefix)) return "notEmpty";
      directories.delete(name);
      entryNames.delete(name);
      directoryMetadata.delete(name);
      watches?.publish({kind:"removed",path:windowsPath(path),entryKind:"directory"});
      return "removed";
    },
    copyFile(source: string, destination: string): ExecuteMoveFileResult {
      const from = key(resolveFileLink(source)), to = key(destination);
      const file = files.get(from);
      if (!file) return "missing";
      if (entryNames.has(to) || directories.has(to)) return "exists";
      if (!directories.has(to.slice(0, Math.max(3, to.lastIndexOf("\\"))))) return "missingParent";
      const data = file.contents;
      store(destination, data instanceof Blob ? data : data.slice());
      const copy = files.get(to)!;
      copy.fields.attributes = file.fields.attributes;
      copy.fields.lastWriteTime = file.fields.lastWriteTime;
      return "moved";
    },
    moveDirectory(source: string, destination: string): ExecuteMoveFileResult {
      const from = key(source), to = key(destination);
      if (from[0] !== to[0]) return "notSameDevice";
      if (!directories.has(from)) return "missing";
      if (from.length === 3 || to.length === 3 || to.startsWith(from + "\\")) return "denied";
      if (from !== to && entryNames.has(to)) return "exists";
      const parent = to.slice(0, Math.max(3, to.lastIndexOf("\\")));
      if (!directories.has(parent)) return "missingParent";
      if (from !== to) {
        // Move identities, not contents. Relative links remain relative to the
        // moved directory, and existing hard links still share storage.
        const prefix = from + "\\";
        for (const path of [...entryNames.keys()]) {
          if (path !== from && !path.startsWith(prefix)) continue;
          const moved = to + path.slice(from.length);
          if (directories.delete(path)) directories.add(moved);
          function relocate<T>(map: Map<string, T>) {
            const value = map.get(path);
            if (value === undefined) return;
            map.delete(path);
            map.set(moved, value);
          }
          relocate(entryNames);
          relocate(directoryMetadata);
          relocate(links);
          relocate(files);
        }
      }
      entryNames.set(to, leaf(destination));
      if (source !== destination)
        watches?.publish({kind:"renamed",from:windowsPath(source),to:windowsPath(destination),entryKind:"directory"});
      return "moved";
    },
    moveFile(source: string,destination: string,replaceExisting: boolean): ExecuteMoveFileResult {
      const from=key(source), to=key(destination);
      if (from[0]!==to[0]) return "notSameDevice";
      if (directories.has(from) || directories.has(to) || to.length===3) return "denied";
      const file=files.get(from);
      const link=links.get(from);
      if (!file && !link) return "missing";
      if (from===to) {
        entryNames.set(to, leaf(destination));
        if (source!==destination)
          watches?.publish({kind:"renamed",from:windowsPath(source),to:windowsPath(destination),entryKind:"file"});
        return "moved";
      }
      if (!replaceExisting && (files.has(to) || links.has(to))) return "exists";
      const parent=to.slice(0,Math.max(3,to.lastIndexOf("\\")));
      if (!directories.has(parent)) return "missingParent";
      if (file && files.get(to)===file) return "moved";
      if (unlink(to)) watches?.publish({kind:"removed",path:windowsPath(destination),entryKind:"file"});
      if (link) {
        links.set(to,link);
        links.delete(from);
      } else {
        files.set(to,file!);
        files.delete(from);
      }
      entryNames.delete(from);
      entryNames.set(to, leaf(destination));
      watches?.publish({kind:"renamed",from:windowsPath(source),to:windowsPath(destination),entryKind:"file"});
      return "moved";
    },
    readFile: (path: string) => files.get(key(resolveFileLink(path)))?.contents,
    canWriteFile(path: string) {
      const name = key(resolveFileLink(path));
      const parent = name.slice(0, Math.max(3, name.lastIndexOf("\\")));
      return directories.has(parent) && !directories.has(name) && !((files.get(name)?.fields.attributes ?? 0) & 1);
    },
    writeFile: store,
    deleteFile(path: string): "deleted" | "missing" | "denied" {
      const name=key(path);
      if (directories.has(name) || ((files.get(name)?.fields.attributes ?? 0)&1)) return "denied";
      if (!unlink(name)) return "missing";
      watches?.publish({kind:"removed",path:windowsPath(path),entryKind:"file"});
      return "deleted";
    },
    removeFile(path: string) {
      if (unlink(key(path))) watches?.publish({kind:"removed",path:windowsPath(path),entryKind:"file"});
    },
  };
}

export async function readBytes(fs: ExecuteFileSystem, path: string, transfer?: ArrayBuffer[]) {
  const contents = await fs.readFile(path);
  // A provider can return a view into a persistent file. Only Blob.arrayBuffer
  // gives us fresh storage that the broker can take without detaching host data.
  if (!(contents instanceof Blob)) return contents;
  const bytes = await contents.arrayBuffer();
  transfer?.push(bytes);
  return new Uint8Array(bytes);
}
