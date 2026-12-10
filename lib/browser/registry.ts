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

type MaybePromise<T> = T | Promise<T>;

export interface ExecuteRegistry {
  /** The provider decides which keys are visible. Windows names are case-insensitive. */
  hasKey(key: RegistryKey, signal: AbortSignal): MaybePromise<boolean>;
  /** Return undefined for a missing value. An empty name denotes the default value. */
  readValue(
    key: RegistryKey,
    name: string,
    signal: AbortSignal,
  ): MaybePromise<RegistryValue | undefined>;
  /** Atomically create a nonvolatile key and missing ancestors, or open the existing key.
   * Return true only if this call created the final key. Enforce the provider's namespace. */
  createKey?(key: RegistryKey, signal: AbortSignal): MaybePromise<boolean>;
  /** Optional. Replace or create a value on an existing key, using raw Windows bytes. */
  writeValue?(key: RegistryKey, name: string, value: RegistryValue, signal: AbortSignal): MaybePromise<void>;
}

type Operation =
  | { op: "registryOpen"; handle: number; path: string; access: number; create?: boolean }
  | { op: "registryQuery"; handle: number; name: string; capacity: number; buffer?: SharedArrayBuffer }
  | { op: "registryWrite"; handle: number; name: string; type: number; bytes: Uint8Array }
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

export function guestRegistry(provider: ExecuteRegistry, signal: AbortSignal) {
  const processes = new Map<number, Map<number, { key: RegistryKey; access: number }>>();
  let next = 1;
  async function request(pid: number, req: Operation) {
    if (signal.aborted) return failure(5);
    const hive = hives.get(req.handle);
    if (!processes.has(pid)) processes.set(pid, new Map());
    const handles = processes.get(pid)!;
    const opened = handles.get(req.handle);
    if (!hive && !opened) return failure(6);
    if (req.op === "registryClose") {
      handles.delete(req.handle);
      return ok();
    }
    const base = opened?.key ?? { hive: hive!, path: "", view: 64 } as RegistryKey;
    try {
      if (req.op === "registryOpen") {
        const flags = req.access & 0x300;
        const allowed = 0x20019 | (provider.writeValue ? 0x6 : 0) | (provider.createKey ? 0x4 : 0);
        const requested = req.access & ~0x300;
        const access = req.create && requested === 0x02000000 // MAXIMUM_ALLOWED
          ? (opened?.access ?? allowed) : requested;
        if (flags === 0x300 || (opened && flags && (flags === 0x200 ? 32 : 64) !== base.view))
          return failure(87);
        if (access & ~allowed || (opened && (access & ~opened.access))) return failure(5);
        if (req.path.length > 16383 || req.path.includes("\0") ||
          (req.path && req.path.split("\\").some(part => !part || part === "." || part === "..")))
          return failure(87);
        if (handles.size >= 4096 || next >= 0x20000000) return failure(8);
        const key = {
          hive: base.hive,
          path: [base.path, req.path].filter(Boolean).join("\\"),
          view: flags ? (flags === 0x200 ? 32 : 64) : base.view,
        } as RegistryKey;
        if (key.path.length > 16383) return failure(87);
        let disposition = 2; // REG_OPENED_EXISTING_KEY
        if (!await provider.hasKey({ ...key }, signal)) {
          if (!req.create) return failure(2);
          if (!provider.createKey || (opened && !(opened.access & 4))) return failure(5);
          if (signal.aborted || processes.get(pid) !== handles) return failure(5);
          disposition = await provider.createKey({ ...key }, signal) ? 1 : 2;
        }
        if (signal.aborted || processes.get(pid) !== handles) return failure(5);
        if (handles.size >= 4096 || next >= 0x20000000) return failure(8);
        const handle = next++;
        handles.set(handle, { key, access });
        return ok(req.create ? [handle, disposition] : [handle]);
      }
      if (req.name.length > 16383 || req.name.includes("\0")) return failure(87);
      if (req.op === "registryWrite") {
        if (!provider.writeValue || (opened && !(opened.access & 2))) return failure(5);
        if (!Number.isInteger(req.type) || req.type < 0 || req.type > 0xffffffff ||
            !(req.bytes instanceof Uint8Array)) return failure(87);
        if (req.bytes.byteLength > maxValueSize) return failure(223);
        await provider.writeValue({ ...base }, req.name, { type: req.type, bytes: req.bytes }, signal);
        return ok();
      }
      if (opened && !(opened.access & 1)) return failure(5);
      const value = await provider.readValue({ ...base }, req.name, signal);
      if (signal.aborted || processes.get(pid) !== handles) return failure(5);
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
  return {
    request,
    release(pid?: number) {
      if (pid === undefined) processes.clear();
      else processes.delete(pid);
    },
  };
}
