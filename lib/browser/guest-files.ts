import type { ExecuteFileSystem } from "./file-system";

type Request =
  | { op: "fileDiskSpace"; path: string; buffer: SharedArrayBuffer }
  | { op: "fileCreateDirectory"; path: string }
  | { op: "fileDelete"; path: string }
  | { op: "fileHandleStat"; handle: number; buffer: SharedArrayBuffer }
  | {
      op: "fileOpen";
      path: string;
      access: number;
      share: number;
      mode: number;
    }
  | { op: "fileBeginRead"; handle: number; count: number }
  | { op: "fileWrite"; handle: number; bytes: Uint8Array }
  | { op: "fileClose"; handle: number }
  | { op: "fileGetPosition"; handle: number }
  | { op: "fileSetPosition"; handle: number; length: number }
  | { op: "fileGetSize"; handle: number }
  | { op: "fileSetEof"; handle: number; length: number };

const CREATE_NEW = 1,
  CREATE_ALWAYS = 2,
  OPEN_EXISTING = 3,
  OPEN_ALWAYS = 4,
  TRUNCATE_EXISTING = 5;
const FILE_READ_DATA = 1,
  FILE_WRITE_DATA = 2,
  FILE_APPEND_DATA = 4;
const GENERIC_ALL = 0x10000000,
  GENERIC_WRITE = 0x40000000,
  GENERIC_READ = 0x80000000;
const FILE_NOT_FOUND = 2,
  ACCESS_DENIED = 5,
  INVALID_HANDLE = 6,
  SHARING_VIOLATION = 32;
const FILE_EXISTS = 80,
  INVALID_PARAMETER = 87,
  ALREADY_EXISTS = 183;

interface Reply {
  status: number;
  values?: number[];
  bytes?: Uint8Array;
}
interface OpenFile {
  pid: number;
  path: string;
  offset: number;
  access: number;
  share: number;
  appendOnly: boolean;
}
interface FileState {
  tail: Promise<void>;
  pending: number;
  handles: Set<OpenFile>;
}

// Separate launches can share the same adapter. Serialize each path's read-modify-write
// operations, including creation checks, across all desktops using that adapter.
const volumes = new WeakMap<ExecuteFileSystem, Map<string, FileState>>();
const volumeIds = new WeakMap<ExecuteFileSystem,{serial: number; next: bigint; files: Map<string,bigint>}>();
let nextVolumeSerial=1;
export function guestFiles(fs: ExecuteFileSystem) {
  const volume = volumes.get(fs) ?? new Map<string, FileState>();
  volumes.set(fs, volume);
  const identity=volumeIds.get(fs) ?? {serial:nextVolumeSerial++,next:1n,files:new Map<string,bigint>()};
  volumeIds.set(fs,identity);
  const handles = new Map<number, OpenFile>();
  const exited = new Set<number>();
  let disposed = false;
  let next = 0x40000001;
  function close(id: number, file: OpenFile) {
    handles.delete(id);
    const key = file.path.toLowerCase();
    const state = volume.get(key)!;
    state.handles.delete(file);
    if (!state.pending && !state.handles.size) volume.delete(key);
  }
  async function request(pid: number, q: Request): Promise<Reply> {
    const byPath = q.op === "fileOpen" || q.op === "fileCreateDirectory" || q.op === "fileDiskSpace" || q.op === "fileDelete";
    const file = byPath ? undefined : handles.get(q.handle);
    if (!byPath && file?.pid !== pid)
      return { status: INVALID_HANDLE };
    const path = byPath ? q.path : file!.path;
    const key = path.toLowerCase();
    const state = volume.get(key) ?? {
      tail: Promise.resolve(),
      pending: 0,
      handles: new Set<OpenFile>(),
    };
    volume.set(key, state);
    ++state.pending;
    const result = state.tail
      .then(async (): Promise<Reply> => {
        if (disposed || exited.has(pid)) return { status: 6 };
        if (q.op === "fileDiskSpace") {
          if (!fs.diskSpace) return {status: 50};
          const space = await fs.diskSpace(path);
          if (!space) return {status: 3};
          const counts = [space.available, space.total, space.free];
          if (counts.some(n => typeof n !== "bigint" || n < 0n || n > 0xffffffffffffffffn) ||
              space.available > space.free || space.available > space.total) return {status: 13};
          const result = new DataView(q.buffer);
          counts.forEach((bytes, i) => result.setBigUint64(i * 8, bytes, true));
          return {status: 0};
        }
        if (q.op === "fileCreateDirectory") {
          if (!fs.createDirectory) return { status: ACCESS_DENIED };
          const result = await fs.createDirectory(path);
          return { status: result === "created" ? 0 : result === "exists" ? ALREADY_EXISTS :
            result === "missingParent" ? 3 : ACCESS_DENIED };
        }
        if (q.op === "fileDelete") {
          if (!fs.deleteFile) return {status:ACCESS_DENIED};
          // The path provider has no open-handle delete-pending objects.
          if (state.handles.size) return {status:SHARING_VIOLATION};
          const result=await fs.deleteFile(path);
          if (result==="deleted") identity.files.delete(key);
          return {status:result==="deleted" ? 0 : result==="missing" ? FILE_NOT_FOUND : ACCESS_DENIED};
        }
        if (q.op === "fileOpen") {
          const read = !!(
            q.access &
            (GENERIC_READ | GENERIC_ALL | FILE_READ_DATA)
          );
          const write = !!(
            q.access &
            (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA)
          );
          const access = Number(read) | (Number(write) << 1);
          if (q.mode < CREATE_NEW || q.mode > TRUNCATE_EXISTING)
            return { status: INVALID_PARAMETER };
          if (
            (write && !fs.writeFile) ||
            (q.mode === TRUNCATE_EXISTING && !write)
          )
            return { status: ACCESS_DENIED };
          for (const other of state.handles)
            if (access & ~other.share || other.access & ~q.share)
              return { status: SHARING_VIOLATION };
          const contents = await fs.readFile(path);
          if (contents && q.mode === CREATE_NEW) return { status: FILE_EXISTS };
          if (
            !contents &&
            (q.mode === OPEN_EXISTING || q.mode === TRUNCATE_EXISTING)
          )
            return { status: FILE_NOT_FOUND };
          const clear =
            !contents ||
            q.mode === CREATE_ALWAYS ||
            q.mode === TRUNCATE_EXISTING;
          if (clear) {
            if (!fs.writeFile) return { status: ACCESS_DENIED };
            await fs.writeFile(path, new Uint8Array());
          }
          if (disposed || exited.has(pid)) return { status: INVALID_HANDLE };
          const id = next;
          next += 4;
          const opened = {
            pid,
            path,
            offset: 0,
            access,
            share: q.share,
            appendOnly:
              !!(q.access & FILE_APPEND_DATA) &&
              !(q.access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA)),
          };
          handles.set(id, opened);
          state.handles.add(opened);
          return {
            status: 0,
            values: [
              id,
              clear
                ? 0
                : contents instanceof Blob
                  ? contents.size
                  : contents!.length,
              contents && (q.mode === CREATE_ALWAYS || q.mode === OPEN_ALWAYS)
                ? ALREADY_EXISTS
                : 0,
            ],
          };
        }
        if (!file || !handles.has(q.handle)) return { status: INVALID_HANDLE };
        if (q.op === "fileHandleStat") {
          if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==52) return {status:INVALID_PARAMETER};
          const info=fs.stat ? await fs.stat(path,{temporary:true}) : undefined;
          const contents=info?.size===undefined ? await fs.readFile(path) : undefined;
          if (info?.kind==="directory" || (!info && !contents)) return {status:FILE_NOT_FOUND};
          const size=info?.size ?? (contents instanceof Blob ? contents.size : contents?.byteLength);
          if (size===undefined || !Number.isSafeInteger(size) || size<0) return {status:INVALID_PARAMETER};
          const data=new DataView(q.buffer);
          data.setUint32(0,info?.temporary ? 0x100 : 0x80,true);
          const times=[info?.creationTime,info?.lastAccessTime,info?.lastWriteTime];
          times.forEach((time,i)=>data.setBigUint64(4+i*8,time ?? 0n,true));
          data.setUint32(28,identity.serial,true);
          const size64=BigInt(size);
          data.setUint32(32,Number(size64>>32n),true);
          data.setUint32(36,Number(size64&0xffffffffn),true);
          data.setUint32(40,1,true);
          let id=identity.files.get(key);
          if (id===undefined) identity.files.set(key,id=identity.next++);
          data.setUint32(44,Number(id>>32n),true);
          data.setUint32(48,Number(id&0xffffffffn),true);
          return {status:0};
        }
        if (q.op === "fileClose") {
          close(q.handle, file);
          return { status: 0 };
        }
        if (q.op === "fileGetPosition") {
          return { status: 0, values: [file.offset >>> 0, Math.floor(file.offset / 0x100000000)] };
        }
        if (q.op === "fileSetPosition") {
          if (!Number.isSafeInteger(q.length) || q.length < 0) return { status: INVALID_PARAMETER };
          file.offset = q.length;
          return { status: 0 };
        }
        if (q.op === "fileGetSize") {
          const info = await fs.stat?.(path);
          const contents = info?.size === undefined ? await fs.readFile(path) : undefined;
          const size = info?.size ?? (contents instanceof Blob ? contents.size : contents?.byteLength);
          if (size === undefined) return { status: FILE_NOT_FOUND };
          if (!Number.isSafeInteger(size) || size < 0) return { status: INVALID_PARAMETER };
          return { status: 0, values: [size >>> 0, Math.floor(size / 0x100000000)] };
        }
        if (q.op === "fileSetEof" && file.appendOnly) return { status: ACCESS_DENIED };
        if (!(file.access & (q.op === "fileBeginRead" ? 1 : 2)))
          return { status: ACCESS_DENIED };
        const contents = await fs.readFile(path);
        if (!contents) return { status: FILE_NOT_FOUND };
        if (q.op === "fileSetEof") {
          if (!Number.isSafeInteger(q.length) || q.length < 0) return { status: INVALID_PARAMETER };
          const length = contents instanceof Blob ? contents.size : contents.length;
          if (length === q.length) return { status: 0 };
          let resized: Uint8Array;
          try { resized = new Uint8Array(q.length); }
          catch { return { status: 8 }; }
          const prefix = contents instanceof Blob
            ? new Uint8Array(await contents.slice(0, q.length).arrayBuffer())
            : contents.subarray(0, q.length);
          resized.set(prefix);
          await fs.writeFile!(path, resized);
          return { status: 0 };
        }
        if (q.op === "fileBeginRead") {
          const end = file.offset + q.count;
          const chunk =
            contents instanceof Blob
              ? new Uint8Array(
                  await contents.slice(file.offset, end).arrayBuffer(),
                )
              : new Uint8Array(contents.subarray(file.offset, end));
          file.offset += chunk.length;
          return { status: 0, bytes: chunk };
        }
        if (!q.bytes.length) return { status: 0, values: [0] };
        const bytes =
          contents instanceof Blob
            ? new Uint8Array(await contents.arrayBuffer())
            : contents;
        const offset = file.appendOnly ? bytes.length : file.offset;
        const updated = new Uint8Array(
          Math.max(bytes.length, offset + q.bytes.length),
        );
        updated.set(bytes);
        updated.set(q.bytes, offset);
        await fs.writeFile!(path, updated);
        file.offset = offset + q.bytes.length;
        return { status: 0, values: [q.bytes.length] };
      })
      .catch((): Reply => ({ status: ACCESS_DENIED }));
    state.tail = result.then(() => {});
    try {
      return await result;
    } finally {
      if (!--state.pending && !state.handles.size) volume.delete(key);
    }
  }
  return {
    request,
    release(pid?: number) {
      if (pid === undefined) disposed = true;
      else exited.add(pid);
      for (const [id, file] of handles)
        if (pid === undefined || file.pid === pid) close(id, file);
    },
  };
}
