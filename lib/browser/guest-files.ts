import type { ExecuteFileSystem, ExecuteFileTimes, FileContents } from "./file-system";
import { queryDirectory, type DirectoryRequest, type DirectoryScan } from "./directory-query.ts";

type Request =
  | DirectoryRequest
  | { op: "fileDiskSpace"; path: string; buffer: SharedArrayBuffer }
  | { op: "fileCreateDirectory"; path: string }
  | { op: "fileDelete"; path: string }
  | { op: "fileRemoveDirectory"; path: string }
  | { op: "fileMove"; source: string; destination: string; replaceExisting: boolean }
  | { op: "fileHandleStat"; handle: number; buffer: SharedArrayBuffer }
  | { op: "fileWatchInfo"; handle: number }
  | { op: "fileRangeLock"; handle: number; start: bigint; length: bigint; unlock: boolean; shared?: boolean; wait?: boolean }
  | { op: "fileFinalPath"; handle: number; opened: boolean; buffer: SharedArrayBuffer }
  | { op: "fileFlush"; handle: number }
  | { op: "fileMap"; handle: number; length: number }
  | { op: "fileMapWrite"; handle: number; offset: number; bytes: Uint8Array }
  | { op: "fileMapClose"; handle: number }
  | { op: "fileSetTimes"; handle: number; times: ExecuteFileTimes }
  | { op: "fileSetAttributes"; path: string; attributes: number }
  | { op: "fileLink"; path: string; target: string }
  | { op: "fileHardLink"; path: string; existing: string }
  | {
      op: "fileOpen";
      directory?: boolean;
      directoryOnly?: boolean;
      allowDirectory?: boolean;
      asynchronous?: boolean;
      fileMode?: number;
      inherit?: boolean;
      path: string;
      access: number;
      share: number;
      mode: number;
    }
  | { op: "fileBeginRead"; handle: number; count: number; native?: boolean; offset?: number; seek?: boolean; executable?: boolean;
      readAhead?: { cursor: BigInt64Array; bytes: Uint8Array }; position?: BigInt64Array }
  | { op: "fileWrite"; handle: number; bytes: Uint8Array; offset?: number }
  | { op: "fileClose"; handle: number }
  | { op: "fileObject"; handle: number; kind: number }
  | { op: "fileFlags"; handle: number; mask: number; flags: number }
  | { op: "fileDuplicate"; handle: number; target: number; access: number; options: number; inherit: boolean }
  | { op: "fileInherit"; target: number; handles: number[] }
  | { op: "fileGetPosition"; handle: number; position?: BigInt64Array }
  | { op: "fileSetPosition"; handle: number; length: number; position?: BigInt64Array }
  | { op: "fileGetSize"; handle: number; withLinkCount?: boolean }
  | { op: "fileSetEof"; handle: number; length: number };

const CREATE_NEW = 1,
  CREATE_ALWAYS = 2,
  OPEN_EXISTING = 3,
  OPEN_ALWAYS = 4,
  TRUNCATE_EXISTING = 5;
const FILE_READ_DATA = 1,
  FILE_WRITE_DATA = 2,
  FILE_APPEND_DATA = 4,
  FILE_EXECUTE = 0x20;
const GENERIC_ALL = 0x10000000,
  GENERIC_EXECUTE = 0x20000000,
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
  directory?: string;
}
const READ_WINDOW = 64 * 1024;
const MAX_READ_WINDOW = 1024 * 1024;
const STREAM_BLOCK = 2 * MAX_READ_WINDOW;

interface ReadBlock {
  file: OpenFile;
  start: number;
  end: number;
  bytes: Promise<Uint8Array | undefined>;
  next?: ReadBlock;
}

interface ReadWindow {
  size: number;
  start: number;
  bytes?: Uint8Array;
}

function contentSize(contents?: FileContents) {
  return contents instanceof Blob ? contents.size : contents?.byteLength;
}

function fileAccess(mask: number) {
  let access=mask&0x0fffffff;
  if (mask&GENERIC_READ) access|=0x120089;
  if (mask&GENERIC_WRITE) access|=0x120116;
  if (mask&GENERIC_EXECUTE) access|=0x1200a0;
  if (mask&GENERIC_ALL) access|=0x1f01ff;
  return access;
}

interface OpenFile {
  window?: ReadWindow;
  // DuplicateHandle creates a new grant on the same file object. Position,
  // locks, sharing and the directory cursor last through its final handle.
  grants: Map<string,{pid: number; handle: number; access: number; flags: number; mapping?: Uint8Array}>;
  snapshot?: FileContents;
  readCursor?: BigInt64Array;
  lastEnd?: number;
  sequentialBytes?: number;
  directory?: DirectoryScan;
  path: string;
  key: string;
  openedPath: string;
  offset: number;
  asynchronous: boolean;
  fileMode: number;
  access: number;
  share: number;
  locks?: RangeLock[];
}
interface RangeLock { start: bigint; end: bigint; shared: boolean }
interface FileState {
  waiters?: {file: OpenFile; lock: RangeLock; resolve: (result: Reply) => void}[];
  tail: Promise<void>;
  pending: number;
  handles: Set<OpenFile>;
}

// Only the current worker can advance the file position locally. A
// competing operation takes it back atomically, so a racing ReadFile either
// consumed its full range before us or must ask the provider for a new one.
function reclaimCursor(file: OpenFile) {
  if (!file.readCursor) return;
  file.offset=Number(Atomics.exchange(file.readCursor,0,-1n));
  file.readCursor=undefined;
}

// A synchronous reader can seek locally even if another handle may change
// the file. Only the position is shared. Each read still checks locks and
// obtains current bytes from the provider, which can grant a separate
// immutable window instead. Any competing operation revokes either grant.
function grantPosition(file: OpenFile, cursor?: BigInt64Array) {
  if (!cursor || file.readCursor || file.asynchronous || file.access !== 1 ||
      !(cursor instanceof BigInt64Array) || cursor.length !== 1 ||
      !(cursor.buffer instanceof SharedArrayBuffer)) return;
  if (Atomics.compareExchange(cursor,0,-1n,BigInt(file.offset))===-1n) file.readCursor=cursor;
}

function conflicts(state: FileState, owner: OpenFile | undefined, start: bigint, end: bigint,
                   mode: "read" | "write" | "shared" | "exclusive" = "read") {
  if (start===end) return false;
  for (const file of state.handles) for (const lock of file.locks??[]) {
    if (lock.start>=end || start>=lock.end) continue;
    if (mode==="read" && (lock.shared || file===owner)) continue;
    if (mode==="write" && file===owner && !lock.shared) continue;
    if (mode==="shared" && (lock.shared || (file===owner && start===lock.start && end===lock.end))) continue;
    return true;
  }
  return false;
}

function grantWaitingLocks(state: FileState) {
  if (!state.waiters) return;
  for (let i=0;i<state.waiters.length;) {
    const {file,lock,resolve}=state.waiters[i];
    if (!state.handles.has(file)) resolve({status:995});
    else if (conflicts(state,file,lock.start,lock.end,lock.shared ? "shared" : "exclusive")) {
      ++i;
      continue;
    } else {
      (file.locks??=[]).push(lock);
      resolve({status:0});
    }
    state.waiters.splice(i,1);
  }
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
  // An inherited handle keeps its numeric value in the child. Closing it
  // there must never remove the parent's grant, or a sibling's grant.
  const handles = new Map<string, OpenFile>();
  const handleKey = (pid: number, handle: number) => pid + ":" + handle;
  // pid is the broker's per-launch owner ID. Never revive a released owner
  // while queued operations might still refer to its grants.
  const exited = new Set<number>();
  let disposed = false;
  let next = 0x40000001;
  // One active stream per launch. Keep its current block and at most one
  // outstanding read on the immutable, unlocked path. Other reads still work
  // if a speculative request fails, is short, or finishes after close.
  let stream: ReadBlock | undefined;
  let fetching = false;
  async function fetchBlock(file: OpenFile, start: number, count: number) {
    fetching = true;
    try {
      const data = await fs.readRange!(file.path, start, count);
      if (data instanceof ArrayBuffer && data.byteLength === count) return new Uint8Array(data);
    } catch {
      // A failed speculative read must not affect the guest's smaller request.
    } finally {
      fetching = false;
    }
  }
  function prepareBlock(file: OpenFile, start: number): ReadBlock {
    const end = Math.min(start + STREAM_BLOCK, file.window!.size);
    return { file, start, end, bytes: fetchBlock(file, start, end - start) };
  }
  async function consumeBlock(block: ReadBlock, start: number, end: number) {
    const first = await block.bytes;
    if (stream !== block) return;
    if (!first) {
      stream = undefined;
      return;
    }
    if (end <= block.end) return first.slice(start - block.start, end - block.start);
    // A request spans at most two blocks. Retain only the one with unread data.
    const next = stream = block.next ?? prepareBlock(block.file, block.end);
    const second = await next.bytes;
    if (stream !== next) return;
    if (!second) {
      stream = undefined;
      return;
    }
    const data = new Uint8Array(end - start);
    data.set(first.subarray(start - block.start));
    data.set(second.subarray(0, end - block.end), block.end - start);
    return data;
  }
  function close(id: string, file: OpenFile) {
    reclaimCursor(file);
    handles.delete(id);
    file.grants.delete(id);
    if (file.grants.size) return;
    if (stream?.file === file) stream = undefined;
    const key = file.key;
    const state = volume.get(key)!;
    state.handles.delete(file);
    grantWaitingLocks(state);
    if (!state.pending && !state.handles.size) volume.delete(key);
  }
  function stateFor(key: string) {
    const state = volume.get(key) ?? {tail: Promise.resolve(), pending: 0, handles: new Set<OpenFile>()};
    volume.set(key,state);
    return state;
  }

  function schedule(keys: string[], operation: () => Promise<Reply>) {
    const states=keys.map(stateFor);
    states.forEach(state=>{++state.pending;});
    const result=Promise.all(states.map(state=>state.tail)).then(operation)
      .catch((error): Reply=>({status:error?.name==="QuotaExceededError" ? 112 : ACCESS_DENIED}));
    const tail=result.then(()=>{});
    states.forEach(state=>{state.tail=tail;});
    return result.finally(()=>{
      states.forEach((state,index)=>{
        if (!--state.pending && !state.handles.size) volume.delete(keys[index]);
      });
    });
  }

  function objectKey(path: string) {
    const identity=fs.fileIdentity?.(path);
    return identity===undefined ? path.toLowerCase() : `\0${identity}`;
  }

  // Take name locks before object locks. Look up identities after the names
  // settle, so simultaneous rename/link requests cannot race a stale lookup.
  function scheduleFiles(paths: string[], operation: () => Promise<Reply>, openKey?: string) {
    const names=[...new Set(paths.map(path=>path.toLowerCase()))];
    return schedule(names,()=>{
      const objects=[...new Set([...paths.map(objectKey),openKey].filter(
        (key): key is string => key!==undefined && key.startsWith("\0")))];
      return objects.length ? schedule(objects,operation) : operation();
    });
  }

  function moveFile(pid: number,q: Extract<Request,{op:"fileMove"}>) {
    const from=q.source.toLowerCase(), to=q.destination.toLowerCase();
    return scheduleFiles([q.source,q.destination],async ()=>{
      if (disposed || exited.has(pid)) return {status:INVALID_HANDLE};
      if (!fs.moveFile) return {status:50};
      const sourceKey=objectKey(q.source), destinationKey=objectKey(q.destination);
      // The adapter represents open handles by path, so it cannot rename
      // an open file and preserve that handle's object identity.
      if (volume.get(sourceKey)?.handles.size || volume.get(destinationKey)?.handles.size)
        return {status:SHARING_VIOLATION};
      const destinationCount=destinationKey!==to && destinationKey!==sourceKey ?
        (await fs.stat?.(q.destination))?.hardLinkCount : undefined;
      const moved=await fs.moveFile(q.source,q.destination,q.replaceExisting);
      if (moved!=="moved") {
        return {status:moved==="missing" ? FILE_NOT_FOUND : moved==="missingParent" ? 3 :
          moved==="exists" ? ALREADY_EXISTS : moved==="notSameDevice" ? 17 : ACCESS_DENIED};
      }
      if (from!==to) {
        const id=identity.files.get(sourceKey);
        identity.files.delete(from);
        if (destinationKey!==sourceKey && (destinationCount ?? 1)===1)
          identity.files.delete(destinationKey);
        if (sourceKey===from && id!==undefined) identity.files.set(to,id);
      }
      return {status:0};
    });
  }

  async function request(pid: number, q: Request): Promise<Reply> {
    if (q.op==="fileInherit") {
      // Only the broker can request inheritance, before launching the
      // primary thread. An explicit list restricts the inheritable set.
      if (disposed || pid===q.target || exited.has(pid) || exited.has(q.target))
        return {status:INVALID_HANDLE};
      const selected=new Set(q.handles), inherited=[];
      for (const [key,file] of handles) {
        const owner=file.grants.get(key)!;
        if (owner.pid!==pid || owner.mapping || !(owner.flags&1) ||
            (selected.size && !selected.has(owner.handle))) continue;
        const child=handleKey(q.target,owner.handle);
        if (handles.has(child)) continue;
        reclaimCursor(file);
        file.grants.set(child,{...owner,pid:q.target});
        handles.set(child,file);
        inherited.push(owner.handle);
      }
      return {status:0,values:inherited};
    }
    if (q.op==="fileMove") return moveFile(pid,q);
    if (q.op==="fileHardLink") {
      if (!fs.createHardLink || !fs.fileIdentity) return {status:50};
      return scheduleFiles([q.path,q.existing],async ()=>{
        if (disposed || exited.has(pid)) return {status:INVALID_HANDLE};
        const result=await fs.createHardLink!(q.path,q.existing);
        return {status:result==="created" ? 0 : result==="exists" ? ALREADY_EXISTS :
          result==="missing" ? FILE_NOT_FOUND : result==="missingParent" ? 3 :
          result==="notSameDevice" ? 17 : ACCESS_DENIED};
      });
    }
    if (q.op==="fileLink") {
      if (!fs.createFileLink || !fs.resolveFileLink) return {status:50};
      return schedule([q.path.toLowerCase()],async ()=>{
        if (disposed || exited.has(pid)) return {status:INVALID_HANDLE};
        const result=fs.createFileLink!(q.path,q.target);
        return {status:result==="created" ? 0 : result==="exists" ? ALREADY_EXISTS :
          result==="missingParent" ? 3 : ACCESS_DENIED};
      });
    }
    const byPath = q.op === "fileOpen" || q.op === "fileCreateDirectory" || q.op === "fileDiskSpace" ||
      q.op === "fileDelete" || q.op === "fileRemoveDirectory" || q.op === "fileSetAttributes";
    const grantId = byPath ? "" : handleKey(pid,q.handle);
    const file = handles.get(grantId);
    const grant = file?.grants.get(grantId);
    if (!byPath && (grant?.pid !== pid ||
        !!grant.mapping !== (q.op==="fileMapWrite" || q.op==="fileMapClose")))
      return { status: INVALID_HANDLE };
    let path = byPath ? q.path : file!.path;
    if (q.op==="fileOpen" && fs.resolveFileLink) {
      try { path=fs.resolveFileLink(path); }
      catch { return {status:1921}; } // ERROR_CANT_RESOLVE_FILENAME
      if (q.mode===CREATE_NEW && path.toLowerCase()!==q.path.toLowerCase()) return {status:FILE_EXISTS};
    }
    // A lock waiter must release the per-path transaction so another
    // handle can close or issue the unlock that will wake it.
    let pendingLock: Promise<Reply> | undefined;
    const result=await scheduleFiles([path],async (): Promise<Reply> => {
        const key=objectKey(path);
        const state=volume.get(key)!;
        if (disposed || exited.has(pid)) return { status: 6 };
        if (file && q.op!=="fileClose" && file.key!==key) return {status:INVALID_HANDLE};
        if (q.op === "fileSetAttributes") {
          if (!Number.isInteger(q.attributes) || q.attributes<0 || q.attributes>0xffffffff ||
              (q.attributes & ~0x31b7)) return {status:INVALID_PARAMETER};
          if (!fs.setFileAttributes) return {status:50};
          const result=await fs.setFileAttributes(path,q.attributes & 0x3127);
          return {status:result==="updated" ? 0 : result==="missing" ? FILE_NOT_FOUND : ACCESS_DENIED};
        }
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
          // A read-only provider can still report a name collision. Windows
          // applications walk existing ancestors with CreateDirectory and
          // treat ERROR_ALREADY_EXISTS as a reason to continue.
          if (!fs.createDirectory)
            return { status: await fs.stat?.(path) ? ALREADY_EXISTS : ACCESS_DENIED };
          const result = await fs.createDirectory(path);
          return { status: result === "created" ? 0 : result === "exists" ? ALREADY_EXISTS :
            result === "missingParent" ? 3 : ACCESS_DENIED };
        }
        if (q.op === "fileDelete") {
          if (!fs.deleteFile)
            return { status: fs.stat && !(await fs.stat(path)) ? FILE_NOT_FOUND : ACCESS_DENIED };
          // The path provider has no open-handle delete-pending objects.
          if (state.handles.size) return {status:SHARING_VIOLATION};
          const linkCount=key.startsWith("\0") ? (await fs.stat?.(path))?.hardLinkCount : undefined;
          const result=await fs.deleteFile(path);
          if (result==="deleted" && (linkCount ?? 1)===1) identity.files.delete(key);
          return {status:result==="deleted" ? 0 : result==="missing" ? FILE_NOT_FOUND : ACCESS_DENIED};
        }
        if (q.op==="fileRemoveDirectory") {
          if (!fs.removeDirectory) return {status:50};
          const result=await fs.removeDirectory(path);
          return {status:result==="removed" ? 0 : result==="missing" ? 3 :
            result==="notEmpty" ? 145 : result==="notDirectory" ? 267 : ACCESS_DENIED};
        }
        if (q.op === "fileOpen") {
          // A queued link change must never open a different file using the
          // previous target's sharing state.
          if (fs.resolveFileLink && fs.resolveFileLink(q.path).toLowerCase()!==path.toLowerCase())
            return {status:1237};
          const read = !!(
            q.access &
            (GENERIC_READ | GENERIC_ALL | FILE_READ_DATA)
          );
          const write = !!(
            q.access &
            (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA)
          );
          const access = Number(read) | (Number(write) << 1);
          const discards = q.mode === CREATE_ALWAYS || q.mode === TRUNCATE_EXISTING;
          if (discards && [...state.handles].some(item => [...item.grants.values()].some(g => g.mapping)))
            return {status:1224};
          if (q.mode < CREATE_NEW || q.mode > TRUNCATE_EXISTING)
            return { status: INVALID_PARAMETER };
          if (
            (write && !fs.writeFile) ||
            (q.mode === TRUNCATE_EXISTING && !write)
          )
            return { status: ACCESS_DENIED };
          const immutable = read && !write && !(q.share & 6);
          let reader: OpenFile | undefined;
          for (const other of state.handles) {
            if ((access | (discards ? 2 : 0)) & ~other.share || other.access & ~q.share)
              return { status: SHARING_VIOLATION };
            // The CLR opens the same image repeatedly while its original
            // FILE_SHARE_READ handle still excludes writers and replacement.
            // state already identifies the file across changes in path casing.
            if (immutable && (other.snapshot || other.window) &&
                [...other.grants].some(([id,owner])=>owner.pid===pid && handles.get(id)===other))
              reader = other;
          }
          // FILE_FLAG_BACKUP_SEMANTICS permits directory handles. Unlike
          // NT FILE_DIRECTORY_FILE, it still accepts ordinary files.
          if (q.directoryOnly) {
            const info=await fs.stat?.(path);
            if (!info) return {status:fs.stat ? FILE_NOT_FOUND : 50};
            if (info.kind!=="directory") return {status:267}; // ERROR_DIRECTORY
            if (!q.directory && !q.allowDirectory) return {status:3};
          }
          const directory=q.directory || q.directoryOnly || (q.allowDirectory && (await fs.stat?.(path))?.kind==="directory");
          if (directory) {
            if (q.mode!==OPEN_EXISTING || write) return {status:ACCESS_DENIED};
            const info=await fs.stat?.(path);
            if (!info) return {status:fs.stat ? FILE_NOT_FOUND : 50};
            if (info.kind!=="directory") return {status:267};
          }
          // Verify each new handle independently before reusing any bytes.
          // A probe alone suffices for metadata and shared-writer handles.
          // Defer even small payloads until the first read on a range provider.
          const canProbe = !directory && q.mode === OPEN_EXISTING && !write && fs.probeRead !== undefined;
          let contents: FileContents | undefined;
          let window: ReadWindow | undefined;
          let length: number | undefined;
          if (directory) length = 0;
          else if (fs.stat && (q.mode === CREATE_NEW || (discards && (!read || fs.probeRead)))) {
            // No old byte survives these dispositions. A readable-open probe
            // still checks a caller requesting read access before truncation.
            const info = await fs.stat(path);
            if (info) {
              if (info.kind === "directory") return {status:ACCESS_DENIED};
              if (q.mode === CREATE_NEW) return {status:FILE_EXISTS};
              if ((info.attributes ?? 0) & 1) return {status:ACCESS_DENIED};
              if (read && await fs.probeRead!(path) === undefined) return {status:FILE_NOT_FOUND};
              length = info.size ?? 0;
            }
          }
          else {
            if (canProbe && (!immutable || reader || fs.readRange)) {
              length = await fs.probeRead!(path);
              if (length === undefined) return {status:FILE_NOT_FOUND};
              if (!Number.isSafeInteger(length) || length < 0) return {status:INVALID_PARAMETER};
              if (reader && state.handles.has(reader) && objectKey(path) === key) {
                if (contentSize(reader.snapshot) === length) contents = reader.snapshot;
                if (reader.window?.size === length) window = reader.window;
              }
              if (immutable && fs.readRange && !contents)
                window ??= {size: length, start: 0};
            }
            if ((!canProbe || immutable) && !window) {
              if (!contents) {
                contents = await fs.readFile(path);
                // A provider can return a view into its own mutable backing
                // store. Take one owned copy before sharing it across readers.
                if (immutable && contents instanceof Uint8Array)
                  contents = new Uint8Array(contents);
              }
              length = contentSize(contents);
            }
          }
          if (length !== undefined && (!Number.isSafeInteger(length) || length < 0))
            return { status: INVALID_PARAMETER };
          if (length !== undefined && q.mode === CREATE_NEW) return { status: FILE_EXISTS };
          if (contents && (write || discards) &&
              (((await fs.stat?.(path))?.attributes ?? 0) & 1)) return {status:ACCESS_DENIED};
          if (
            length === undefined &&
            (q.mode === OPEN_EXISTING || q.mode === TRUNCATE_EXISTING)
          )
            return { status: FILE_NOT_FOUND };
          const clear = length === undefined || discards;
          if (clear) {
            if (!fs.writeFile) return { status: ACCESS_DENIED };
            try {
              await fs.writeFile(path, new Uint8Array());
            } catch (error) {
              // A missing parent and a denied create take different paths
              // in .NET. Only probe on failed creation, never on a hot open.
              const slash=path.lastIndexOf("\\");
              if (length===undefined && fs.stat && slash>=2) {
                const parent=path.slice(0,slash===2 ? 3 : slash);
                if ((await fs.stat(parent))?.kind!=="directory") return {status:3}; // ERROR_PATH_NOT_FOUND
              }
              throw error;
            }
          }
          if (disposed || exited.has(pid)) return { status: INVALID_HANDLE };
          if (next>=0x50000000) return {status:4};
          const id = next;
          next += 4;
          const openedKey=objectKey(path);
          const opened = {
            grants:new Map([[handleKey(pid,id),{pid,handle:id,access:fileAccess(q.access),flags:q.inherit ? 1 : 0}]]),
            // Reuse the immutable bytes fetched at open only while this
            // read-only handle excludes both writers and replacement.
            snapshot: immutable && !clear ? contents : undefined,
            window,
            path,
            key:openedKey,
            openedPath:q.path,
            directory:directory ? {index:0} : undefined,
            offset: 0,
            asynchronous: !!q.asynchronous,
            fileMode: q.fileMode ?? (q.asynchronous ? 0 : 0x20),
            access,
            share: q.share,
          };
          handles.set(handleKey(pid,id),opened);
          stateFor(openedKey).handles.add(opened);
          return {
            status: 0,
            values: [
              id,
              clear ? 0 : length!,
              length !== undefined && (q.mode === CREATE_ALWAYS || q.mode === OPEN_ALWAYS)
                ? ALREADY_EXISTS
                : 0,
            ],
          };
        }
        if (!file || !grant || !handles.has(grantId)) return { status: INVALID_HANDLE };
        const access=grant.access;
        if (q.op==="fileMapClose") {
          close(grantId,file);
          return {status:0};
        }
        if (q.op==="fileMap") {
          const required=FILE_READ_DATA|FILE_WRITE_DATA;
          if (file.directory || (access&required)!==required || !fs.writeFile) return {status:ACCESS_DENIED};
          if (!Number.isSafeInteger(q.length) || q.length<=0) return {status:INVALID_PARAMETER};
          if (next>=0x50000000) return {status:4};
          const contents=await fs.readFile(path);
          if (!contents) return {status:FILE_NOT_FOUND};
          // Keep a private baseline. A later flush must not overwrite ordinary
          // WriteFile calls to untouched parts of the same file.
          let bytes: Uint8Array;
          try { bytes=new Uint8Array(q.length); } catch { return {status:8}; }
          bytes.set(contents instanceof Blob ? new Uint8Array(await contents.slice(0,q.length).arrayBuffer())
            : contents.subarray(0,q.length));
          if (q.length>contentSize(contents)!) await fs.writeFile(path,new Uint8Array(bytes));
          if (!handles.has(grantId)) return {status:INVALID_HANDLE};
          // Internal references cannot be used as regular guest file handles.
          // They keep the share reservation alive after CloseHandle(file).
          const id=next+2;
          next+=4;
          file.grants.set(handleKey(pid,id),{pid,handle:id,access:required,flags:0,mapping:new Uint8Array(bytes)});
          handles.set(handleKey(pid,id),file);
          return {status:0,values:[id],bytes};
        }
        if (q.op==="fileMapWrite") {
          const previous=grant.mapping!, offset=q.offset;
          if (!Number.isSafeInteger(offset) || offset<0 || !(q.bytes instanceof Uint8Array) ||
              offset+q.bytes.length>previous.length) return {status:INVALID_PARAMETER};
          let i=0;
          while (i<q.bytes.length && q.bytes[i]===previous[offset+i]) i++;
          if (i===q.bytes.length) return {status:0};
          const contents=await fs.readFile(path);
          if (!contents) return {status:FILE_NOT_FOUND};
          const updated=contents instanceof Blob ? new Uint8Array(await contents.arrayBuffer()) : new Uint8Array(contents);
          if (updated.length<previous.length) return {status:1224};
          for (;i<q.bytes.length;i++) {
            if (q.bytes[i]!==previous[offset+i]) updated[offset+i]=q.bytes[i];
          }
          await fs.writeFile!(path,updated);
          previous.set(q.bytes,offset);
          return {status:0};
        }
        if (q.op==="fileObject") {
          if (q.kind===16) return {status:0,values:[file.fileMode]};
          if (q.kind===2) {
            const objects=new Set(handles.values());
            return {status:0,values:[objects.size,handles.size,objects.size,handles.size]};
          }
          const attributes=(grant.flags&1)*2+(grant.flags>>>1);
          return {status:0,values:[access,file.grants.size,file.grants.size,attributes]};
        }
        if (q.op==="fileFlags") {
          if (q.mask&~3) return {status:INVALID_PARAMETER};
          const previous=grant.flags;
          grant.flags=(previous&~q.mask)|(q.flags&q.mask);
          return {status:0,values:[previous]};
        }
        if (q.op==="fileDuplicate") {
          if (!Number.isInteger(q.target) || q.target<=0 || exited.has(q.target)) return {status:INVALID_HANDLE};
          if (q.options&~3) return {status:INVALID_PARAMETER};
          if ((q.options&1) && (grant.flags&2)) return {status:ACCESS_DENIED};
          const rights=(q.options&2) || q.access===0x2000000 ? access : fileAccess(q.access);
          if (rights&~access) return {status:ACCESS_DENIED};
          if (next>=0x50000000) return {status:4};
          const id=next;
          next+=4;
          file.grants.set(handleKey(q.target,id),{pid:q.target,handle:id,access:rights,flags:q.inherit ? 1 : 0});
          handles.set(handleKey(q.target,id),file);
          if (q.options&1) close(grantId,file);
          return {status:0,values:[id]};
        }
        reclaimCursor(file);
        if (q.op==="fileQueryDirectory" || q.op==="fileWatchInfo") {
          if (!file.directory) return {status:267};
          if (!(access & FILE_READ_DATA)) return {status:ACCESS_DENIED};
          if (q.op==="fileWatchInfo") return {status:0,directory:file.path};
          return queryDirectory(fs,file.path,file.directory,q);
        }
        if (q.op==="fileBeginRead" && q.native) {
          if (!(access & FILE_READ_DATA)) return {status:ACCESS_DENIED};
          if (file.directory) return {status:1}; // STATUS_INVALID_DEVICE_REQUEST
          if (file.asynchronous) return {status:50};
        }
        if (file.directory && q.op!=="fileClose" && q.op!=="fileFinalPath" &&
            q.op!=="fileHandleStat" && !(q.op==="fileGetSize" && q.withLinkCount))
          return {status:ACCESS_DENIED};
        if (q.op==="fileRangeLock") {
          if (!(access & 7)) return {status:ACCESS_DENIED};
          // A lock on another handle, even in a different process group,
          // must exclude any future reads out of an existing window.
          for (const owner of state.handles) reclaimCursor(owner);
          const {start,length}=q;
          // LockFileEx takes an unsigned length. Whole-file locks commonly
          // extend beyond EOF all the way to MAXULONGLONG.
          if (typeof start!=="bigint" || typeof length!=="bigint" || start<0n || length<=0n ||
              length>0xffffffffffffffffn || start+length>0x10000000000000000n) return {status:INVALID_PARAMETER};
          const end=start+length;
          if (q.unlock) {
            const index=file.locks?.findIndex(lock=>lock.start===start && lock.end===end) ?? -1;
            if (index<0) return {status:158}; // ERROR_NOT_LOCKED
            file.locks!.splice(index,1);
            grantWaitingLocks(state);
          } else {
            const lock={start,end,shared:!!q.shared};
            if (conflicts(state,file,start,end,lock.shared ? "shared" : "exclusive")) {
              if (!q.wait) return {status:33}; // ERROR_LOCK_VIOLATION
              pendingLock=new Promise(resolve=>(state.waiters??=[]).push({file,lock,resolve}));
              return {status:0};
            }
            (file.locks??=[]).push(lock);
          }
          return {status:0};
        }
        if (q.op === "fileFinalPath") {
          const name=q.opened ? file.openedPath : file.path;
          if (!(q.buffer instanceof SharedArrayBuffer) || name.length*2>q.buffer.byteLength)
            return {status:INVALID_PARAMETER};
          const output=new Uint16Array(q.buffer);
          for (let i=0;i<name.length;++i) output[i]=name.charCodeAt(i);
          return {status:0,values:[name.length]};
        }
        // Each write awaits the provider. This queued request waits for all
        // earlier writes to the same path before it can complete.
        if (q.op === "fileFlush") return {status:access & 6 ? 0 : ACCESS_DENIED};
        if (q.op === "fileSetTimes") {
          if (!(access&0x100)) return {status:ACCESS_DENIED};
          if (!fs.setFileTimes) return {status:50};
          const times: ExecuteFileTimes={};
          for (const field of ["creationTime","lastAccessTime","lastWriteTime"] as const) {
            const value=q.times[field];
            if (value===undefined || value===0n || value===0xffffffffffffffffn) continue;
            if (typeof value!=="bigint" || value<0n || value>0x7fffffffffffffffn)
              return {status:INVALID_PARAMETER};
            times[field]=value;
          }
          const result=await fs.setFileTimes(path,times);
          return {status:result==="updated" ? 0 : result==="missing" ? FILE_NOT_FOUND : ACCESS_DENIED};
        }
        if (q.op === "fileHandleStat") {
          if (!(q.buffer instanceof SharedArrayBuffer) || q.buffer.byteLength!==52) return {status:INVALID_PARAMETER};
          const info=fs.stat ? await fs.stat(path,{temporary:true,volumeSerialNumber:true}) : undefined;
          const directory=info?.kind==="directory";
          if (directory!==!!file.directory) return {status:FILE_NOT_FOUND};
          const known = info?.size ?? contentSize(file.snapshot) ?? file.window?.size;
          const contents = !directory && known === undefined ? await fs.readFile(path) : undefined;
          if (!info && known === undefined && !contents) return {status:FILE_NOT_FOUND};
          const size = directory ? 0 : known ?? contentSize(contents);
          if (size===undefined || !Number.isSafeInteger(size) || size<0) return {status:INVALID_PARAMETER};
          const serial=info?.volumeSerialNumber ?? identity.serial;
          if (!Number.isInteger(serial) || serial<0 || serial>0xffffffff) return {status:INVALID_PARAMETER};
          const data=new DataView(q.buffer);
          const attributes=((info?.attributes ?? 0)&0x3127) | (info?.temporary ? 0x100 : 0);
          data.setUint32(0,(directory ? attributes|0x10 : attributes) || 0x80,true);
          const times=[info?.creationTime,info?.lastAccessTime,info?.lastWriteTime];
          times.forEach((time,i)=>data.setBigUint64(4+i*8,time ?? 0n,true));
          data.setUint32(28,serial,true);
          const size64=BigInt(size);
          data.setUint32(32,Number(size64>>32n),true);
          data.setUint32(36,Number(size64&0xffffffffn),true);
          data.setUint32(40,info?.hardLinkCount ?? 1,true);
          let id=identity.files.get(key);
          if (id===undefined) identity.files.set(key,id=identity.next++);
          data.setUint32(44,Number(id>>32n),true);
          data.setUint32(48,Number(id&0xffffffffn),true);
          // FileAllInformation also reports the grant's access mask and
          // the shared file position after reclaimCursor above.
          return {status:0,values:[access,file.offset>>>0,Math.floor(file.offset/0x100000000),
            file.fileMode]};
        }
        if (q.op === "fileClose") {
          if (grant.flags&2) return {status:ACCESS_DENIED};
          close(grantId,file);
          return { status: 0 };
        }
        if (q.op === "fileGetPosition") {
          grantPosition(file,q.position);
          return { status: 0, values: [file.offset >>> 0, Math.floor(file.offset / 0x100000000)] };
        }
        if (q.op === "fileSetPosition") {
          if (!Number.isSafeInteger(q.length) || q.length < 0) return { status: INVALID_PARAMETER };
          file.offset = q.length;
          grantPosition(file,q.position);
          return { status: 0 };
        }
        if (q.op === "fileGetSize") {
          const known = contentSize(file.snapshot) ?? file.window?.size;
          if (known !== undefined && !q.withLinkCount)
            return {status:0, values:[known >>> 0, Math.floor(known / 0x100000000)]};
          const info = await fs.stat?.(path);
          if (file.directory || info?.kind==="directory") {
            if (!file.directory || info?.kind!=="directory") return {status:FILE_NOT_FOUND};
            return {status:0,values:[0,0,info.hardLinkCount ?? 1,1]};
          }
          const contents = info?.size === undefined && known === undefined ? await fs.readFile(path) : undefined;
          const size = info?.size ?? known ?? contentSize(contents);
          if (size === undefined) return { status: FILE_NOT_FOUND };
          if (!Number.isSafeInteger(size) || size < 0) return { status: INVALID_PARAMETER };
          const values=[size >>> 0, Math.floor(size / 0x100000000)];
          if (q.withLinkCount) values.push(info?.hardLinkCount ?? 1);
          return {status:0,values};
        }
        const appendOnly=!!(access&FILE_APPEND_DATA) && !(access&FILE_WRITE_DATA);
        if (q.op === "fileSetEof" && appendOnly) return { status: ACCESS_DENIED };
        // The image loader can populate a SEC_IMAGE view from FILE_EXECUTE
        // without granting the caller a general-purpose ReadFile handle.
        const image=q.op==="fileBeginRead" && q.executable && q.offset!==undefined && q.seek===false;
        if (!(access & (q.op === "fileBeginRead" ? 1 : 6)) && !(image && (access&FILE_EXECUTE)))
          return { status: ACCESS_DENIED };
        if (q.op === "fileBeginRead") {
          const start = q.offset ?? file.offset;
          if (!Number.isSafeInteger(start) || start < 0 || q.count !== (q.count >>> 0))
            return { status: INVALID_PARAMETER };
          const end = start + q.count;
          if (conflicts(state,file,BigInt(start),BigInt(start)+BigInt(q.count))) return {status:33};
          const ahead = q.readAhead;
          const size = contentSize(file.snapshot) ?? file.window?.size;
          // Compound files can coordinate readers with locks beyond EOF.
          // A window only contains actual bytes. A lock held by this handle,
          // a shared lock or a lock outside that range cannot deny those reads.
          // New locks reclaim the cursor, and no cursor is lent while a waiter
          // could acquire a conflicting range when another handle closes.
          const readable = (ahead || file.window) && size !== undefined && !state.waiters?.length &&
            !conflicts(state,file,0n,BigInt(size));
          const streaming = stream?.file === file && file.lastEnd === start &&
            start >= stream.start && start < stream.end ? stream : undefined;
          const grant = !streaming && ahead && size !== undefined && !file.asynchronous && q.offset === undefined &&
            ahead.cursor instanceof BigInt64Array && ahead.cursor.length === 3 &&
            ahead.cursor.buffer instanceof SharedArrayBuffer &&
            ahead.bytes instanceof Uint8Array && ahead.bytes.buffer instanceof SharedArrayBuffer &&
            ahead.bytes.length >= READ_WINDOW && ahead.bytes.length <= MAX_READ_WINDOW &&
            !(ahead.bytes.length & (ahead.bytes.length - 1)) &&
            q.count > 0 && q.count <= 4096 && start < size && readable;
          const sequential = file.window && readable && !grant && !file.asynchronous &&
            q.offset === undefined && q.count > 0 && q.count <= STREAM_BLOCK && start < file.window.size;
          if (stream?.file === file && (!sequential || !streaming)) stream = undefined;
          let prefetched: Uint8Array | undefined;
          if (sequential && streaming) {
            prefetched = await consumeBlock(streaming, start, Math.min(end, file.window!.size));
            if (!handles.has(grantId)) return { status: INVALID_HANDLE };
          }
          let chunk: Uint8Array;
          if (prefetched) {
            chunk = prefetched;
          } else if (file.window && (!q.count || start >= file.window.size)) {
            chunk = new Uint8Array();
          } else if (grant || (file.window && readable && q.count <= READ_WINDOW / 2)) {
            // Keep at most one window per immutable file. A single tail window
            // also covers backward seeks through an archive's directory.
            const cached = file.window;
            const capacity = grant ? ahead.bytes.length : READ_WINDOW;
            // A larger request follows a consumed window. Start at the next
            // byte even near EOF so a trailing read never refetches a prefix.
            let base = capacity > READ_WINDOW ? start :
              Math.min(Math.floor(start / 4096) * 4096, Math.max(0, size! - READ_WINDOW));
            let view: Uint8Array;
            if (cached) {
              if (cached.bytes && start >= cached.start && Math.min(end, cached.size) <= cached.start + cached.bytes.length) {
                base = cached.start;
                view = cached.bytes;
              } else {
                const count = Math.min(capacity, cached.size - base);
                const buffer = await fs.readRange!(path, base, count);
                if (buffer === undefined) return {status:FILE_NOT_FOUND};
                if (!(buffer instanceof ArrayBuffer) || buffer.byteLength > count) return {status:INVALID_PARAMETER};
                if (buffer.byteLength < count) return {status:1237}; // changed since the probe
                cached.start = base;
                view = new Uint8Array(buffer);
                // The worker owns the large window. Don't retain another
                // megabyte for every open handle after transferring it.
                cached.bytes = count <= READ_WINDOW ? view : undefined;
              }
            } else {
              const snapshot = file.snapshot!;
              view = snapshot instanceof Blob
                ? new Uint8Array(await snapshot.slice(base, base + capacity).arrayBuffer())
                : snapshot.subarray(base, base + capacity);
            }
            if (!handles.has(grantId)) return {status:INVALID_HANDLE};
            const at = start - base;
            chunk = view.slice(at, at + q.count);
            if (grant) {
              ahead.bytes.set(view);
              ahead.cursor[1] = BigInt(base);
              ahead.cursor[2] = BigInt(base + view.length);
              file.readCursor = ahead.cursor;
              Atomics.store(ahead.cursor, 0, BigInt(start + chunk.length));
            }
          } else if (!file.snapshot && fs.readRange) {
            const count = file.window ? Math.min(q.count, file.window.size - start) : q.count;
            const buffer = await fs.readRange(path, start, count);
            if (buffer === undefined) return { status: FILE_NOT_FOUND };
            if (!(buffer instanceof ArrayBuffer) || buffer.byteLength > count)
              return { status: INVALID_PARAMETER };
            if (file.window && buffer.byteLength < count) return { status: 1237 };
            chunk = new Uint8Array(buffer);
          } else {
            const contents = file.snapshot ?? await fs.readFile(path);
            if (!contents) return { status: FILE_NOT_FOUND };
            chunk = contents instanceof Blob
              ? new Uint8Array(await contents.slice(start, end).arrayBuffer())
              : new Uint8Array(contents.subarray(start, end));
          }
          // Section reads use an independent offset. A positioned ReadFile
          // on a synchronous handle updates the shared cursor atomically.
          if (q.offset === undefined || (q.seek && !file.asynchronous && chunk.length))
            file.offset = start + chunk.length;
          if (sequential && (!streaming || prefetched) && handles.has(grantId)) {
            const consecutive = file.lastEnd === start;
            file.sequentialBytes = chunk.length + (consecutive ? file.sequentialBytes ?? 0 : 0);
            file.lastEnd = start + chunk.length;
            if (stream?.file === file && file.lastEnd === stream.end) stream = stream.next;
            else if (prefetched && stream?.file === file && !stream.next && !fetching &&
                     stream.end < file.window!.size) {
              // The guest has started consuming this block. Overlap work on
              // its remaining bytes with the next read, without chasing EOF.
              stream.next = prepareBlock(file, stream.end);
            }
            // Wait for at least two consecutive reads totalling 512 KiB.
            // A seek or close can discard a block while it is still in flight.
            if (consecutive && file.sequentialBytes >= MAX_READ_WINDOW / 2 &&
                file.lastEnd < file.window!.size && !stream && !fetching)
              stream = prepareBlock(file, file.lastEnd);
          } else file.lastEnd = undefined;
          if (q.offset===undefined && handles.has(grantId)) grantPosition(file,q.position);
          return { status: 0, bytes: chunk };
        }
        const contents = file.snapshot ?? await fs.readFile(path);
        if (!contents) return { status: FILE_NOT_FOUND };
        if (q.op === "fileSetEof") {
          if (!Number.isSafeInteger(q.length) || q.length < 0) return { status: INVALID_PARAMETER };
          const length = contents instanceof Blob ? contents.size : contents.length;
          if (length === q.length) return { status: 0 };
          if (q.length<length && [...state.handles].some(item => [...item.grants.values()].some(g => g.mapping)))
            return {status:1224}; // ERROR_USER_MAPPED_FILE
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
        if (!q.bytes.length) return { status: 0, values: [0] };
        const bytes =
          contents instanceof Blob
            ? new Uint8Array(await contents.arrayBuffer())
            : contents;
        const offset = appendOnly || q.offset === -1 ? bytes.length : q.offset ?? file.offset;
        if (!Number.isSafeInteger(offset) || offset < 0 || !Number.isSafeInteger(offset + q.bytes.length))
          return {status:INVALID_PARAMETER};
        if (conflicts(state,file,BigInt(offset),BigInt(offset)+BigInt(q.bytes.length),"write")) return {status:33};
        let updated: Uint8Array;
        try { updated = new Uint8Array(Math.max(bytes.length, offset + q.bytes.length)); }
        catch { return {status:8}; }
        updated.set(bytes);
        updated.set(q.bytes, offset);
        await fs.writeFile!(path, updated);
        if (q.offset === undefined || !file.asynchronous) file.offset = offset + q.bytes.length;
        return { status: 0, values: [q.bytes.length] };
    },file?.key);
    return pendingLock ?? result;
  }
  return {
    request,
    release(pid?: number) {
      if (pid === undefined) disposed = true;
      else exited.add(pid);
      for (const [id, file] of handles)
        if (pid === undefined || file.grants.get(id)?.pid === pid) close(id, file);
    },
  };
}
