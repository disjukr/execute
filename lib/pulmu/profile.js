// Same-origin, optional launch hints. IndexedDB never supplies executable
// code, paths or pointers. A profile can only request a fresh translation
// of a relative address in an image the guest already mapped.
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
      return records.filter(row => Number.isSafeInteger(row.rva) && row.rva >= 0 &&
          row.rva <= 0xffffffff && Number.isSafeInteger(row.runs) && row.runs > 0)
        .sort((a,b) => b.runs - a.runs || a.rva - b.rva).map(row => row.rva);
    },
    learn(image, rva) {
      return access("readwrite", store => {
        const prior = store.get([image, rva]);
        prior.onsuccess = () => {
          const n = prior.result?.runs;
          store.put({image, rva, runs:Number.isSafeInteger(n) && n > 0 ? n + 1 : 1});
        };
        return () => true;
      }, false);
    },
  };
}
