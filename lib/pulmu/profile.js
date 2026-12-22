// Same-origin, optional launch hints. IndexedDB never supplies executable
// code, paths or pointers. A profile can only request a fresh translation
// of relative addresses in an image the guest already mapped.
export function pulmuHints(rows) {
  const address = n => Number.isSafeInteger(n) && n >= 0 && n <= 0xffffffff;
  const valid = rows.filter(row => address(row.rva) && Number.isSafeInteger(row.runs) && row.runs > 0)
    .sort((a,b) => b.runs - a.runs || a.rva - b.rva);
  const rvas = new Set(valid.map(row => row.rva)), cycles = [];
  for (const {rva,cycle} of valid) {
    if (!Array.isArray(cycle) || cycle.length < 2 || cycle[0]?.[0] !== rva) continue;
    // A distinct entry and at least one byte per retired instruction
    // must fit alongside each snapshot header in the compiler input.
    const seen = new Set();
    let size = 0;
    for (const pair of cycle) {
      if (!Array.isArray(pair) || !address(pair[0]) || seen.has(pair[0]) ||
          !Number.isSafeInteger(pair[1]) || pair[1] < 1 || (size += 16 + pair[1]) > 4096) break;
      seen.add(pair[0]);
    }
    if (seen.size !== cycle.length) continue;
    for (const pc of seen) rvas.add(pc);
    cycles.push(cycle.map(([at,n]) => [at,n]));
  }
  return {rvas:[...rvas],cycles};
}

export function createPulmuProfiles() {
  let connection;
  function open() {
    return connection ??= new Promise((resolve, reject) => {
      const request = indexedDB.open("execute-pulmu", 1);
      request.onupgradeneeded = () => {
        request.result.createObjectStore("functions", {keyPath:["image", "rva"]});
      };
      request.onerror = () => reject(request.error);
      request.onblocked = () => resolve(null);
      request.onsuccess = () => {
        const db = request.result;
        db.onversionchange = () => {
          db.close();
          connection = undefined;
        };
        resolve(db);
      };
    }).catch(() => null);
  }
  async function access(mode, action, fallback) {
    try {
      const db = await open();
      if (!db) return fallback;
      return await new Promise((resolve, reject) => {
        const tx = db.transaction("functions", mode);
        const result = action(tx.objectStore("functions"));
        tx.oncomplete = () => resolve(result());
        tx.onabort = () => reject(tx.error);
      });
    } catch { return fallback; }
  }
  return {
    async load(image) {
      const records = await access("readonly", store => {
        const query = store.getAll(IDBKeyRange.bound([image, 0], [image, 0xffffffff]));
        return () => query.result;
      }, []);
      return pulmuHints(records);
    },
    learn(image, rva, cycle, update = false) {
      return access("readwrite", store => {
        const prior = store.get([image, rva]);
        prior.onsuccess = () => {
          const n = prior.result?.runs;
          const runs = Number.isSafeInteger(n) && n > 0 ? n + (update ? 0 : 1) : 1;
          store.put({image, rva, runs, cycle:cycle ?? prior.result?.cycle});
        };
        return () => true;
      }, false);
    },
  };
}
