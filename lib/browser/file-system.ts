import { windowsPath } from "./windows-path";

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
  /** The backing filesystem marks this entry FILE_ATTRIBUTE_TEMPORARY. */
  temporary?: boolean;
  /** Byte size, if available without reading the file. Directory sizes are zero. */
  size?: number;
  /** Windows FILETIME values in 100 ns since 1601. Unavailable times read as zero. */
  creationTime?: bigint;
  lastAccessTime?: bigint;
  lastWriteTime?: bigint;
  /** Optional media type of this guest drive root, not the host's mount type. */
  driveType?: "removable" | "fixed" | "network" | "optical" | "ramdisk";
}

/** A provider may emit rescan instead of an incomplete or ambiguous delta. */
export type ExecuteDirectoryWatchEvent =
  | { kind: "rescan" }
  | { kind: "added" | "removed" | "changed"; path: string; entryKind?: "file" | "directory" }
  | { kind: "renamed"; from: string; to: string; entryKind?: "file" | "directory" };

export interface ExecuteDirectoryWatchOptions {
  signal: AbortSignal;
  recursive?: true;
}

export interface ExecuteFileSystem {
  /** Inspect an absolute guest Windows path. Return undefined if absent.
   * With driveType, the requested path is a drive root; omit the field when
   * its type is unknown. Reject on permission failure instead of reporting absence. */
  stat?(path: string, fields?: { temporary?: true; driveType?: true }): ExecuteFileStat | undefined | Promise<ExecuteFileStat | undefined>;
  /** Read an absolute Windows path. Return undefined when it does not exist. */
  readFile(
    path: string,
  ): FileContents | undefined | Promise<FileContents | undefined>;
  /** Replace the entire file. Resolve after the new contents are available to readers. */
  writeFile?(path: string, contents: Uint8Array): void | Promise<void>;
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

export function memoryFileSystem(initial: Record<string, FileContents> = {}) {
  const files = new Map<string, FileContents>();
  const key = (path: string) => windowsPath(path).toLowerCase();
  for (const [path, contents] of Object.entries(initial))
    files.set(key(path), contents);
  return {
    readFile: (path: string) => files.get(key(path)),
    writeFile(path: string, contents: FileContents) {
      files.set(key(path), contents);
    },
    removeFile(path: string) {
      files.delete(key(path));
    },
  };
}

export async function readBytes(fs: ExecuteFileSystem, path: string) {
  const contents = await fs.readFile(path);
  return contents instanceof Blob
    ? new Uint8Array(await contents.arrayBuffer())
    : contents;
}
