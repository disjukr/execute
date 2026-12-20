export type RegistryHive =
  | "HKEY_CLASSES_ROOT"
  | "HKEY_CURRENT_USER"
  | "HKEY_LOCAL_MACHINE"
  | "HKEY_USERS"
  | "HKEY_CURRENT_CONFIG";

export interface RegistryKey {
  hive: RegistryHive;
  /** Backslash-separated subkey path, without a leading slash. */
  path: string;
  view: 32 | 64;
}

export interface RegistryValue {
  /** Native REG_* type code. For example, REG_SZ is 1 and REG_DWORD is 4. */
  type: number;
  /** Raw Windows bytes (e.g. NUL-terminated UTF-16LE for REG_SZ). */
  bytes: Uint8Array;
}

export interface RegistryKeyInfo {
  className: string;
  subkeyCount: number;
  maxSubkeyNameLength: number;
  maxSubkeyClassLength: number;
  valueCount: number;
  maxValueNameLength: number;
  maxValueDataLength: number;
  /** Native FILETIME in 100-nanosecond units. */
  lastWriteTime: bigint;
}

type MaybePromise<T> = T | Promise<T>;

export interface RegistrySubkey {
  name: string;
  className: string;
  /** Native FILETIME in 100-nanosecond units. */
  lastWriteTime: bigint;
}

export interface ExecuteRegistry {
  /** The provider decides which keys are visible. Windows names are case-insensitive. */
  hasKey(key: RegistryKey, signal: AbortSignal): MaybePromise<boolean>;
  /** Return undefined for a missing value. An empty name denotes the default value. */
  readValue(
    key: RegistryKey,
    name: string,
    signal: AbortSignal,
  ): MaybePromise<RegistryValue | undefined>;
  /** Opt in only when readValue enforces key visibility itself. Allows a
   * single read by path for locale and shell settings, without a prior hasKey. */
  readValueChecksKey?: boolean;
  /** Atomically create a nonvolatile key and missing ancestors, or open the existing key.
   * Return true only if this call created the final key. Enforce the provider's namespace. */
  createKey?(key: RegistryKey, signal: AbortSignal): MaybePromise<boolean>;
  /** Optional. Replace or create a value on an existing key, using raw Windows bytes. */
  writeValue?(key: RegistryKey, name: string, value: RegistryValue, signal: AbortSignal): MaybePromise<void>;
  /** Return the named value at this zero-based enumeration index. */
  enumerateValue?(key: RegistryKey, index: number, signal: AbortSignal): MaybePromise<(RegistryValue & { name: string }) | undefined>;
  /** Optional read-ahead for consecutive indices on one open handle.
   * Return up to count entries in enumeration order, or an empty array at the end. */
  enumerateValues?(key: RegistryKey, index: number, count: number, signal: AbortSignal):
    MaybePromise<readonly (RegistryValue & { name: string })[]>;
  /** Return the immediate child key at a zero-based enumeration index. */
  enumerateKey?(key: RegistryKey, index: number, signal: AbortSignal): MaybePromise<RegistrySubkey | undefined>;
  /** Optional consecutive subkeys, with the same contract as enumerateValues. */
  enumerateKeys?(key: RegistryKey, index: number, count: number, signal: AbortSignal): MaybePromise<readonly RegistrySubkey[]>;
  /** Return metadata for this key. String lengths use UTF-16 units, data lengths use bytes. */
  queryKeyInfo?(key: RegistryKey, signal: AbortSignal): MaybePromise<RegistryKeyInfo | undefined>;
  /** Delete this key only. Reject keys that still contain subkeys. */
  deleteKey?(key: RegistryKey, signal: AbortSignal): MaybePromise<"deleted" | "missing" | "hasSubkeys">;
  /** Delete one named value. An empty name denotes the default value. */
  deleteValue?(key: RegistryKey, name: string, signal: AbortSignal): MaybePromise<boolean>;
}

type Operation =
  | { op: "registryOpen"; handle: number; path: string; access: number; create?: boolean }
  | { op: "registryQuery"; handle: number; path?: string; name: string; capacity: number; buffer?: SharedArrayBuffer }
  | { op: "registryWrite"; handle: number; name: string; type: number; bytes: Uint8Array }
  | { op: "registryEnumValue"; handle: number; index: number; buffer: SharedArrayBuffer }
  | { op: "registryEnumKey"; handle: number; index: number; infoClass: number; buffer: SharedArrayBuffer }
  | { op: "registryQueryInfo"; handle: number; buffer: SharedArrayBuffer }
  | { op: "registryDelete"; handle: number }
  | { op: "registryDeleteValue"; handle: number; name: string }
  | { op: "registryNotify"; handle: number; filter: number; subtree: boolean; thread: number }
  | { op: "registryNotifyWait"; subscription: number }
  | { op: "registryClose"; handle: number };

const hives = new Map<number, RegistryHive>([
  [0x80000000, "HKEY_CLASSES_ROOT"],
  [0x80000001, "HKEY_CURRENT_USER"],
  [0x80000002, "HKEY_LOCAL_MACHINE"],
  [0x80000003, "HKEY_USERS"],
  [0x80000005, "HKEY_CURRENT_CONFIG"],
]);
const ok = (values: number[] = []) => ({ status: 0, values });
const failure = (status: number) => ({ status, values: [] as number[] });
const maxValueSize = 65536;
const uint32 = (value: number) => Number.isInteger(value) && value >= 0 && value <= 0xffffffff;
const validName = (name: string) => typeof name === "string" && name.length <= 16383 && !name.includes("\0");
// Map generic rights before checking the actual provider and parent handle.
// Keep the WOW64 view selectors and MAXIMUM_ALLOWED out of the rights mask.
function keyAccess(mask: number, maximum: number) {
  let access = mask & ~(0xf0000000 | 0x02000000 | 0x300);
  if (mask & 0x80000000) access |= 0x20019; // GENERIC_READ
  if (mask & 0x40000000) access |= 0x20006; // GENERIC_WRITE
  if (mask & 0x20000000) access |= 0x20019; // GENERIC_EXECUTE
  if (mask & 0x10000000) access |= 0xf003f; // GENERIC_ALL
  if (mask & 0x02000000) access |= maximum;
  return access;
}

function subkeyPath(input: string) {
  if (!validName(input)) return;
  // RegOpenKey accepts one trailing separator, never empty interior names.
  const path = input.endsWith("\\") ? input.slice(0, -1) : input;
  if (input && path.split("\\").some(part => !part || part === "." || part === "..")) return;
  return path;
}
const validFileTime = (time: bigint) => typeof time === "bigint" && time>=0n && time<=0x7fffffffffffffffn;
function writeText(view: DataView, offset: number, text: string) {
  for (let i=0;i<text.length;++i) view.setUint16(offset+2*i,text.charCodeAt(i),true);
}

function writeFullKeyInfo(info: RegistryKeyInfo, buffer: SharedArrayBuffer) {
  if (!validName(info.className) || !validFileTime(info.lastWriteTime)) return failure(13);
  const size = 44+2*info.className.length;
  const values = [0,44,2*info.className.length,info.subkeyCount,2*info.maxSubkeyNameLength,
    2*info.maxSubkeyClassLength,info.valueCount,2*info.maxValueNameLength,info.maxValueDataLength];
  if (!values.every(uint32)) return failure(13);
  if (size > buffer.byteLength) return failure(122);
  const view = new DataView(buffer,0,size);
  view.setBigUint64(0,info.lastWriteTime,true);
  values.forEach((n,i)=>view.setUint32(8+i*4,n,true));
  writeText(view,44,info.className);
  return ok([size]);
}

// Keep at most one contiguous page of each kind per desktop. An isolated
// lookup, restart or seek always goes to the provider. Only the same open
// handle can consume the next item, and mutations invalidate in-flight reads.
type RegistryHandle = { key: RegistryKey; access: number; deleted?: boolean };
function enumerator<T>(
  signal: AbortSignal,
  single: (key: RegistryKey, index: number, signal: AbortSignal) => MaybePromise<T | undefined>,
  page?: (key: RegistryKey, index: number, count: number, signal: AbortSignal) => MaybePromise<readonly T[]>,
) {
  type Scan = { owner: RegistryHandle; next: number; items: readonly T[]; pos: number };
  let scan: Scan | undefined;
  return {
    reset(owner?: RegistryHandle) {
      if (!owner || scan?.owner === owner) scan = undefined;
    },
    async read(owner: RegistryHandle | undefined, key: RegistryKey, index: number) {
      if (!owner || !page) return single({ ...key }, index, signal);
      const current = scan?.owner === owner && scan.next === index ? scan : undefined;
      if (current && current.pos < current.items.length) {
        current.next++;
        return current.items[current.pos++];
      }
      // Do not read ahead for callers that only probe the first item.
      // While the request is pending, a close, seek or write can drop it.
      const pending: Scan = { owner, next:-1, items:[], pos:0 };
      scan = pending;
      let result: T | undefined;
      if (current) {
        const count = Math.min(64, 0x100000000 - index);
        const items = await page({ ...key }, index, count, signal);
        if (!Array.isArray(items) || items.length > count) throw Error("Invalid registry page");
        pending.items = items;
        pending.pos = 1;
        result = items[0];
      } else {
        result = await single({ ...key }, index, signal);
      }
      if (result !== undefined) pending.next = index + 1;
      return result;
    },
  };
}

export function guestRegistry(provider: ExecuteRegistry, signal: AbortSignal) {
  type Handles = Map<number, RegistryHandle>;
  const values = provider.enumerateValue && enumerator(signal,
    provider.enumerateValue.bind(provider), provider.enumerateValues?.bind(provider));
  const keys = provider.enumerateKey && enumerator(signal,
    provider.enumerateKey.bind(provider), provider.enumerateKeys?.bind(provider));
  type Watch = {
    pid: number;
    handle: number;
    thread: number;
    key: RegistryKey;
    subtree: boolean;
    filter: number;
    completion: Promise<number>;
    finish(status: number): void;
  };
  const processes = new Map<number, Handles>();
  const watches = new Map<number, Watch>();
  const canNotify = !!(provider.createKey || provider.writeValue || provider.deleteKey || provider.deleteValue);
  let next = 1;
  let nextWatch = 1;
  let mutationQueue = Promise.resolve();

  function finishWatches(predicate: (watch: Watch) => boolean,status: number) {
    for (const watch of watches.values()) if (predicate(watch)) watch.finish(status);
  }
  function changes(key: RegistryKey, filter: number) {
    keys?.reset();
    values?.reset();
    const path=key.path.toUpperCase();
    finishWatches(watch => {
      if (!(watch.filter&filter) || watch.key.view!==key.view || watch.key.hive!==key.hive) return false;
      const watched=watch.key.path.toUpperCase();
      return watched===path || (watch.subtree && (!watched || path.startsWith(watched+"\\")));
    },0);
  }
  function keyNameChanged(key: RegistryKey) {
    changes({...key,path:key.path.slice(0,Math.max(0,key.path.lastIndexOf("\\")))},1);
  }
  function release(pid?: number) {
    keys?.reset();
    values?.reset();
    for (const [id,watch] of watches) if (pid===undefined || watch.pid===pid) {
      watch.finish(995);
      watches.delete(id);
    }
    if (pid===undefined) processes.clear();
    else processes.delete(pid);
  }
  signal.addEventListener("abort",()=>release(),{once:true});

  async function serve(pid: number, req: Operation, handles: Handles) {
    if (signal.aborted || processes.get(pid) !== handles) return failure(5);
    if (req.op==="registryNotifyWait") {
      const watch=watches.get(req.subscription);
      if (watch?.pid!==pid) return failure(6);
      const status=await watch.completion;
      watches.delete(req.subscription);
      return status ? failure(status) : ok();
    }
    const hive = hives.get(req.handle);
    const opened = handles.get(req.handle);
    if (!hive && !opened) return failure(6);
    if (opened && req.op !== "registryEnumValue") values?.reset(opened);
    if (opened && req.op !== "registryEnumKey") keys?.reset(opened);
    if (req.op === "registryClose") {
      finishWatches(watch=>watch.pid===pid && watch.handle===req.handle,0);
      handles.delete(req.handle);
      return ok();
    }
    if (opened?.deleted) return failure(1018);
    const base = opened?.key ?? { hive: hive!, path: "", view: 64 } as RegistryKey;
    const live = () => !signal.aborted && processes.get(pid) === handles &&
      handles.get(req.handle) === opened && !opened?.deleted;
    try {
      if (req.op==="registryNotify") {
        if (!canNotify) return failure(50);
        if (opened && !(opened.access & 0x10)) return failure(5);
        if (!uint32(req.filter) || !(req.filter&15) || (req.filter&~0x1000000f) ||
          typeof req.subtree!=="boolean" || !uint32(req.thread) || !req.thread) return failure(87);
        if (nextWatch>0xffffffff) return failure(8);
        const id=nextWatch++;
        let finish!: (status: number) => void;
        const completion=new Promise<number>(resolve=>{finish=resolve;});
        watches.set(id,{pid,handle:req.handle,thread:req.filter&0x10000000 ? 0: req.thread,
          key:base,subtree:req.subtree,filter:req.filter,completion,finish});
        return ok([id]);
      }
      if (req.op === "registryOpen") {
        const flags = req.access & 0x300;
        const allowed = 0x20019 | (provider.writeValue ? 0x6 : 0) | (provider.createKey ? 0x4 : 0)
          | (provider.deleteValue ? 0x2 : 0)
          | (provider.deleteKey ? 0x10000 : 0);
        const requested = keyAccess(req.access, opened?.access ?? allowed);
        // KEY_ALL_ACCESS and GENERIC_ALL include ACL and link rights that the
        // registry bridge does not implement. Map the aggregate to its concrete
        // operations only when the provider supports every mutation. Explicit
        // requests for unsupported rights and parent restrictions still apply.
        const access = requested === 0xf003f && provider.writeValue && provider.deleteValue &&
          provider.createKey && provider.deleteKey ? allowed : requested;
        if (flags === 0x300 || (opened && flags && (flags === 0x200 ? 32 : 64) !== base.view))
          return failure(87);
        const path = subkeyPath(req.path);
        if (path === undefined) return failure(87);
        // RegDeleteKey opens a distinct child with DELETE. Its parent can
        // be read-only. The provider still authorizes the actual deletion.
        const childDelete = path && !req.create ? 0x10000 : 0;
        if (access & ~allowed || (opened && (access & ~(opened.access | childDelete)))) return failure(5);
        if (handles.size >= 4096 || next >= 0x20000000) return failure(8);
        const key = {
          hive: base.hive,
          path: [base.path, path].filter(Boolean).join("\\"),
          view: flags ? (flags === 0x200 ? 32 : 64) : base.view,
        } as RegistryKey;
        if (key.path.length > 16383) return failure(87);
        let disposition = 2; // REG_OPENED_EXISTING_KEY
        if (!await provider.hasKey({ ...key }, signal)) {
          if (!req.create) return failure(2);
          if (!provider.createKey || (opened && !(opened.access & 4))) return failure(5);
          if (signal.aborted || processes.get(pid) !== handles) return failure(5);
          const missing=[key];
          if (watches.size) {
            // Creating a deep key can also create ancestors. Check from the
            // leaf upward so a non-recursive parent watch sees its new child.
            for (let end=key.path.lastIndexOf("\\");end>0;end=key.path.lastIndexOf("\\",end-1)) {
              const ancestor={...key,path:key.path.slice(0,end)};
              if (await provider.hasKey(ancestor,signal)) break;
              missing.push(ancestor);
            }
          }
          if (signal.aborted || processes.get(pid) !== handles) return failure(5);
          disposition = await provider.createKey({ ...key }, signal) ? 1 : 2;
          if (disposition===1) missing.forEach(keyNameChanged);
        }
        if (signal.aborted || processes.get(pid) !== handles) return failure(5);
        if (handles.size >= 4096 || next >= 0x20000000) return failure(8);
        const handle = next++;
        handles.set(handle, { key, access });
        return ok(req.create ? [handle, disposition] : [handle]);
      }
      if (req.op === "registryDelete") {
        if (!provider.deleteKey) return failure(50);
        if (!opened || !(opened.access & 0x10000) || !base.path) return failure(5);
        const result = await provider.deleteKey({ ...base }, signal);
        if (result === "missing") return failure(2);
        if (result === "hasSubkeys") return failure(1020);
        if (result !== "deleted") return failure(13);
        const path=base.path.toUpperCase();
        finishWatches(watch=>watch.key.hive===base.hive && watch.key.view===base.view &&
          watch.key.path.toUpperCase()===path,0);
        keyNameChanged(base);
        for (const entries of processes.values()) for (const entry of entries.values())
          if (entry.key.hive === base.hive && entry.key.view === base.view &&
              entry.key.path.toUpperCase() === path) entry.deleted = true;
        return ok();
      }
      if (req.op === "registryEnumValue") {
        if (!values) return failure(50);
        if (opened && !(opened.access & 1)) return failure(5);
        if (!uint32(req.index)) return failure(87);
        const value = await values.read(opened, base, req.index);
        if (!live()) return failure(5);
        if (!value) return failure(259);
        if (!validName(value.name) || !uint32(value.type) || !(value.bytes instanceof Uint8Array))
          return failure(13);
        if (value.bytes.length > maxValueSize) return failure(223);
        const dataOffset = (20+2*value.name.length+3)&~3;
        const size = dataOffset+value.bytes.length;
        if (size > req.buffer.byteLength) return failure(122);
        const view = new DataView(req.buffer,0,size);
        const lengths = [0,value.type,dataOffset,value.bytes.length,2*value.name.length];
        lengths.forEach((n,i)=>view.setUint32(i*4,n,true));
        writeText(view,20,value.name);
        new Uint8Array(req.buffer,20+2*value.name.length,dataOffset-20-2*value.name.length).fill(0);
        new Uint8Array(req.buffer,dataOffset,value.bytes.length).set(value.bytes);
        return ok([size]);
      }
      if (req.op === "registryQueryInfo") {
        if (!provider.queryKeyInfo) return failure(50);
        if (opened && !(opened.access & 1)) return failure(5);
        const info = await provider.queryKeyInfo({ ...base }, signal);
        if (!live()) return failure(5);
        if (!info) return failure(2);
        return writeFullKeyInfo(info,req.buffer);
      }
      if (req.op === "registryEnumKey") {
        if (!keys) return failure(50);
        if (opened && !(opened.access & 8)) return failure(5); // KEY_ENUMERATE_SUB_KEYS
        if (!uint32(req.index) || ![0,1,2].includes(req.infoClass)) return failure(87);
        if (req.index>0x7fffffff) return failure(259);
        const child=await keys.read(opened,base,req.index);
        if (!live()) return failure(5);
        if (!child) return failure(259);
        if (!validName(child.name) || !child.name || child.name.includes("\\") ||
            !validName(child.className) || !validFileTime(child.lastWriteTime)) return failure(13);
        if (req.infoClass===2) {
          if (!provider.queryKeyInfo) return failure(50);
          const path=[base.path,child.name].filter(Boolean).join("\\");
          if (path.length>16383) return failure(87);
          const info=await provider.queryKeyInfo({...base,path},signal);
          if (!live()) return failure(5);
          return info ? writeFullKeyInfo(info,req.buffer) : failure(2);
        }
        const node=req.infoClass===1;
        const header=node ? 24 : 16;
        const nameSize=2*child.name.length,classSize=node ? 2*child.className.length : 0;
        const size=header+nameSize+classSize;
        if (size>req.buffer.byteLength) return failure(122);
        const view=new DataView(req.buffer,0,size);
        view.setBigUint64(0,child.lastWriteTime,true);
        view.setUint32(8,0,true);
        if (node) {
          view.setUint32(12,classSize ? header+nameSize : 0xffffffff,true);
          view.setUint32(16,classSize,true);
        }
        view.setUint32(header-4,nameSize,true);
        writeText(view,header,child.name);
        if (classSize) writeText(view,header+nameSize,child.className);
        return ok([size]);
      }
      if (!validName(req.name)) return failure(87);
      if (req.op === "registryDeleteValue") {
        if (!provider.deleteValue || (opened && !(opened.access & 2))) return failure(5);
        if (!await provider.deleteValue({ ...base }, req.name, signal)) return failure(2);
        changes(base,4);
        return ok();
      }
      if (req.op === "registryWrite") {
        if (!provider.writeValue || (opened && !(opened.access & 2))) return failure(5);
        if (!Number.isInteger(req.type) || req.type < 0 || req.type > 0xffffffff ||
            !(req.bytes instanceof Uint8Array)) return failure(87);
        if (req.bytes.byteLength > maxValueSize) return failure(223);
        await provider.writeValue({ ...base }, req.name, { type: req.type, bytes: req.bytes }, signal);
        changes(base,4);
        return ok();
      }
      if (opened && !(opened.access & 1)) return failure(5);
      const target = { ...base };
      if (req.path !== undefined) {
        if (!hive || provider.readValueChecksKey !== true) return failure(5);
        const path = subkeyPath(req.path);
        if (path === undefined) return failure(87);
        target.path = path;
      }
      const value = await provider.readValue(target, req.name, signal);
      if (!live()) return failure(5);
      if (!value) return failure(2);
      if (!Number.isInteger(value.type) || value.type < 0 || value.type > 0xffffffff ||
          !(value.bytes instanceof Uint8Array)) return failure(13);
      const size = value.bytes.byteLength;
      if (size > maxValueSize) return failure(223);
      if (req.buffer) {
        if (req.capacity < size) return { status: 234, values: [value.type, size] };
        new Uint8Array(req.buffer, 0, size).set(value.bytes);
      }
      return ok([value.type, size]);
    } catch {
      return failure(5);
    }
  }
  function request(pid: number, req: Operation) {
    if (!processes.has(pid)) processes.set(pid,new Map());
    const handles=processes.get(pid)!;
    if (!canNotify ||
        !["registryOpen","registryDelete","registryDeleteValue","registryWrite","registryNotify"].includes(req.op))
      return serve(pid,req,handles);
    // Complete guest handle invalidation before a concurrent open can observe
    // the replacement of a deleted key at the same provider path.
    const result=mutationQueue.then(()=>serve(pid,req,handles));
    mutationQueue=result.then(()=>{},()=>{});
    return result;
  }
  return {
    canQueryPath: provider.readValueChecksKey === true,
    request,
    release,
    releaseThread(pid: number,tid: number) {
      finishWatches(watch=>watch.pid===pid && watch.thread===tid,0);
    },
  };
}
