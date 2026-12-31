// SPDX-License-Identifier: MIT
// The cache is optional, origin-local and contains no guest memory
// snapshots. Keep the profile key independent of the compiler build.
export function createPulmuPageCache(storage,{moduleLimit=1024,profileLimit=2048}={}) {
  let opening;
  function database() {
    storage ??= globalThis.indexedDB;
    if (!storage) return;
    return opening ??= new Promise(resolve => {
      let abandoned = false;
      const request = storage.open("execute-pulmu-pages", 2);
      request.onblocked = request.onerror = () => {
        abandoned = true;
        opening = undefined;
        resolve();
      };
      request.onupgradeneeded = ({oldVersion}) => {
        const db=request.result;
        const modules=oldVersion ? request.transaction.objectStore("modules") : db.createObjectStore("modules");
        modules.createIndex("used","used");
        db.createObjectStore("profiles").createIndex("used","used");
        // Keep the original page keys for replay. Old modules enter the
        // eviction order before any records touched by the new host.
        if (oldVersion===1) {
          const legacy=modules.openCursor();
          legacy.onsuccess=()=>{
            const row=legacy.result;
            if (!row) return;
            row.update({...row.value,used:0});
            row.continue();
          };
        }
      };
      request.onsuccess = () => {
        const db = request.result;
        if (abandoned) { db.close(); return; }
        db.onversionchange = () => { db.close(); opening = undefined; };
        resolve(db);
      };
    });
  }
  async function access(name,mode,action) {
    try {
      const db = await database();
      if (!db) return;
      return await new Promise(resolve => {
        const tx = db.transaction(name, mode);
        tx.onabort = tx.onerror = () => resolve();
        const request = action(tx.objectStore(name));
        tx.oncomplete = () => resolve(request?.result);
      });
    } catch {
      // Private profiles, unavailable storage and quota errors are misses.
    }
  }
  function write(name,rows,limit) {
    return access(name,"readwrite",store=>{
      const used=Date.now();
      for (const [key,record] of rows) store.put({...record,used},key);
      const count=store.count();
      count.onsuccess=()=>{
        if (count.result<=limit) return;
        // Trim in one transaction. Never deserialize a module just to
        // discard it. Leave room for the next burst of compilations.
        let excess=count.result-limit+Math.floor(limit/8);
        const oldest=store.index("used").openKeyCursor();
        oldest.onsuccess=()=>{
          const row=oldest.result;
          if (!row) return;
          store.delete(row.primaryKey);
          if (--excess>0) row.continue();
        };
      };
    });
  }
  const range=image=>IDBKeyRange.bound([image],[image,[]]);
  return {
    async list(image) {
      return await access("modules","readonly",store=>store.getAllKeys(range(image))) ?? [];
    },
    read: key => access("modules","readonly",store=>store.get(key)),
    write: (key,record) => write("modules",[[key,record]],moduleLimit),
    async profiles(scope) {
      return await access("profiles","readonly",store=>store.getAll(range(scope))) ?? [];
    },
    learn: rows => write("profiles",rows,profileLimit),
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

export async function storePulmuPage(cache, build, {disk,bytes}, {starts,wasm,compileMs}) {
  if (!disk || !wasm || wasm.byteLength>256*1024) return;
  try {
    const digest = await pulmuPageDigest(build, disk, bytes, starts, wasm);
    await cache.write(disk, {build,starts,wasm,digest,compileMs});
  } catch {
    // Compiled code is already usable in memory.
  }
}

export async function restorePulmuPage(cache, build, {disk,bytes,entries,measure,tier}) {
  if (!disk) return;
  const baseline=tier==="tier1";
  if ((!baseline && tier!=="tier3") || disk.length!==5 || disk[3]!==tier) return;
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
    // Coarse recency avoids repeated writes to the same hot image.
    if (record.used!==undefined && Date.now()-record.used>=3600000)
      void cache.write(disk, record);
    const compileMs=Number.isFinite(record.compileMs) && record.compileMs>0 ? record.compileMs : browserMs;
    return {module,starts,tier:baseline?1:3,deopt:true,cache:"disk",elapsed:browserMs,compileMs,wasmBytes:wasm.length,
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
