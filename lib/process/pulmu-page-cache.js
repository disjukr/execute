// SPDX-License-Identifier: MIT
// The cache is optional, origin-local and contains no guest memory
// snapshots. Keep the profile key independent of the compiler build.
export function createPulmuPageCache(storage) {
  let opening;
  function database() {
    storage ??= globalThis.indexedDB;
    if (!storage) return;
    return opening ??= new Promise(resolve => {
      let abandoned = false;
      const request = storage.open("execute-pulmu-pages", 1);
      request.onblocked = request.onerror = () => {
        abandoned = true;
        opening = undefined;
        resolve();
      };
      request.onupgradeneeded = () => request.result.createObjectStore("modules");
      request.onsuccess = () => {
        const db = request.result;
        if (abandoned) { db.close(); return; }
        db.onversionchange = () => { db.close(); opening = undefined; };
        resolve(db);
      };
    });
  }
  async function access(mode, action) {
    try {
      const db = await database();
      if (!db) return;
      return await new Promise(resolve => {
        const tx = db.transaction("modules", mode);
        tx.onabort = tx.onerror = () => resolve();
        const request = action(tx.objectStore("modules"));
        tx.oncomplete = () => resolve(request.result);
      });
    } catch {
      // Private profiles, unavailable storage and quota errors are misses.
    }
  }
  return {
    async list(image) {
      return await access("readonly", store => store.getAllKeys(IDBKeyRange.bound([image],[image,[]]))) ?? [];
    },
    read: key => access("readonly", store => store.get(key)),
    write: (key, record) => access("readwrite", store => store.put(record, key)),
  };
}

// Validate every input to code generation, the list of public entries and
// the entire Wasm payload as one record. This detects damage in storage
// owned by this origin. It does not authenticate another script on it.
async function pulmuPageDigest(build, id, bytes, starts, wasm) {
  const meta = new TextEncoder().encode(JSON.stringify([build, id, bytes.length, starts, wasm.length]));
  const payload = new Uint8Array(meta.length + bytes.length + wasm.length);
  payload.set(meta);
  payload.set(bytes, meta.length);
  payload.set(wasm, meta.length + bytes.length);
  return new Uint8Array(await crypto.subtle.digest("SHA-256", payload));
}

export async function storePulmuPage(cache, build, {disk,bytes}, {starts,wasm}) {
  if (!disk || !wasm) return;
  try {
    const digest = await pulmuPageDigest(build, disk, bytes, starts, wasm);
    await cache.write(disk, {build,starts,wasm,digest});
  } catch {
    // Compiled code is already usable in memory.
  }
}

export async function restorePulmuPage(cache, build, {disk,bytes,entries,measure}) {
  if (!disk) return;
  try {
    const begin = measure && performance.now();
    const record = await cache.read(disk);
    if (!record || record.build !== build) return;
    const {wasm, starts, digest} = record;
    if (!(wasm instanceof Uint8Array) || !(digest instanceof Uint8Array) || digest.length !== 32 ||
        !Array.isArray(starts) || !starts.length || starts.length > 4096 ||
        !starts.every(rva => Number.isInteger(rva) && rva >= 0 && rva < 4096) ||
        !entries.every(rva => starts.includes(rva))) return;
    const expected = await pulmuPageDigest(build, disk, bytes, starts, wasm);
    if (!expected.every((value,i) => digest[i] === value)) return;
    const start = performance.now();
    const module = new WebAssembly.Module(wasm);
    const browserMs = performance.now() - start;
    return {module,starts,tier:2,deopt:true,cache:"disk",elapsed:browserMs,
      ...(measure && {metrics:{browserMs,lookupMs:start-begin,wasmBytes:wasm.length,timings:{}}})};
  } catch {
    // Unsupported Wasm, partial writes and cache failures are misses.
  }
}

// Decode only section metadata. A candidate is compiled from immutable
// file bytes. The ordinary loader still checks mapped bytes after fixups.
export function pulmuExecutableSections(file) {
  if (!file || file.length < 64) return [];
  const view = new DataView(file.buffer, file.byteOffset, file.length);
  const u16 = i => view.getUint16(i, true), u32 = i => view.getUint32(i, true);
  const nt = u32(60), optional = nt + 24;
  if (u16(0) !== 0x5a4d || optional > file.length || u32(nt) !== 0x4550) return [];
  const begin = optional + u16(nt + 20), end = begin + 40 * u16(nt + 6);
  if (end > file.length) return [];
  const sections = [];
  for (let at = begin; at < end; at += 40) {
    if (!(u32(at + 36) & 0x20000000)) continue;
    const rva = u32(at + 12), raw = u32(at + 20), length = u32(at + 16);
    const size = u32(at + 8) || length;
    if (!length || raw + length > file.length || rva + size > 0x100000000) continue;
    sections.push({rva,raw,length,size});
  }
  return sections;
}

export function pulmuExecutableWindow(file, sections, rva, length) {
  if (!Number.isInteger(rva) || rva < 0 || rva >= 0x100000000 || rva % 4096 ||
      (length !== 4096 && length !== 4110)) return;
  const bytes = new Uint8Array(length);
  for (let done = 0; done < length; done += 4096) {
    const pc = rva + done;
    const section = sections.find(s => pc >= s.rva && pc < s.rva + s.size);
    if (!section) return;
    const offset = pc - section.rva;
    const n = Math.min(4096, length - done, section.length - offset);
    if (n <= 0) return;
    const start = section.raw + offset;
    bytes.set(file.subarray(start, start + n), done);
  }
  return bytes;
}
