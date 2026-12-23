// SPDX-License-Identifier: MIT
// Launch hints are independent of optional compiled modules. They can
// request only relative addresses in an image the guest already mapped.
export function pulmuHints(rows) {
  const address = n => Number.isSafeInteger(n) && n >= 0 && n <= 0xffffffff;
  const valid = rows.filter(row => address(row?.rva) && Number.isSafeInteger(row.runs) && row.runs > 0)
    .sort((a,b) => b.runs - a.runs || a.rva - b.rva);
  const rvas = new Set(valid.map(row => row.rva)), cycles = [], paths = [], forwards = [], bound = [];
  for (const {rva,forward} of valid) {
    if (!forward) continue;
    const {jump,length,key,target} = forward;
    if ((jump === undefined ? length === 1 : address(jump) && jump !== rva) &&
        Number.isInteger(length) && length > 0 && length < 64 &&
        typeof key === "string" && key && address(target)) {
      if (jump !== undefined) rvas.add(jump);
      forwards.push({rva,jump,length,key,target});
    }
  }
  for (const {rva,cycle,returnRva} of valid) {
    if (!Array.isArray(cycle) || cycle.length < 2 || cycle[0]?.[0] !== rva || cycle[0]?.[2] !== undefined) continue;
    if (returnRva !== undefined && (!address(returnRva) ||
        !(cycle.length === 2 || (cycle.length === 3 && cycle[2]?.[0] === returnRva && cycle[2]?.[2] === undefined)) ||
        returnRva === rva || Math.abs(returnRva-rva) > 4096)) continue;
    // An entry header and at least one byte per retired instruction
    // must fit alongside each snapshot header in the compiler input.
    const seen = new Set(), members = [], ids = [];
    let size = 0;
    for (const pair of cycle) {
      if (!Array.isArray(pair) || !address(pair[0]) ||
          !Number.isSafeInteger(pair[1]) || pair[1] < 1 || (size += 16 + pair[1]) > 4096) break;
      const [at,n,key] = pair;
      if (key !== undefined && (typeof key !== "string" || !key)) break;
      const id = at+":"+(key ?? "");
      if (id === ids.at(-1) || (returnRva !== undefined && seen.has(id))) break;
      ids.push(id);
      seen.add(id);
      members.push(key ? [at,n,key] : [at,n]);
    }
    if (members.length !== cycle.length || ids.at(-1) === ids[0]) continue;
    // A longer period can repeat a PC only when a single-instruction
    // jump in that period has distinct successors. Preserve their order.
    if (seen.size !== ids.length) {
      const jumps = new Map();
      const alternate = members.some(([,length],i) => {
        if (length !== 1) return false;
        const next = ids[(i+1)%ids.length];
        if (jumps.has(ids[i])) return jumps.get(ids[i]) !== next;
        jumps.set(ids[i],next);
        return false;
      });
      if (!alternate) continue;
    }
    for (const [at,,key] of members) if (!key) rvas.add(at);
    if (members.some(m=>m.length === 3)) bound.push({members,returnRva});
    else if (returnRva !== undefined) paths.push({members,returnRva});
    else cycles.push(members);
  }
  const advanced = valid.filter(row => row.tier === "tier2").map(row => row.rva);
  const layouts = [];
  for (const {tier,rva,layout} of valid) {
    if (tier !== "tier2" || !layout) continue;
    const {length,delta} = layout;
    if (Number.isInteger(length) && length >= 1 && length <= 4096 && Number.isInteger(delta) && address(rva+delta))
      layouts.push([rva,{length,delta}]);
  }
  return {rvas:[...rvas],cycles,...(paths.length && {paths}),...(advanced.length && {advanced}),
    ...(layouts.length && {layouts}),...(forwards.length && {forwards}),...(bound.length && {bound})};
}

export function createPulmuProfiles() {
  let connection;
  function open() {
    return connection ??= new Promise((resolve, reject) => {
      const request = indexedDB.open("execute-pulmu", 2);
      let blocked = false;
      request.onupgradeneeded = ({oldVersion}) => {
        if (oldVersion < 1) request.result.createObjectStore("functions", {keyPath:["image", "rva"]});
        request.result.createObjectStore("modules", {keyPath:["image", "rva", "tier"]});
      };
      request.onerror = () => reject(request.error);
      request.onblocked = () => { blocked = true; resolve(null); };
      request.onsuccess = () => {
        const db = request.result;
        if (blocked) { db.close(); return; }
        db.onversionchange = () => {
          db.close();
          connection = undefined;
        };
        resolve(db);
      };
    }).catch(() => null);
  }
  async function access(mode, action, fallback, name = "functions") {
    try {
      const db = await open();
      if (!db) return fallback;
      return await new Promise((resolve, reject) => {
        const tx = db.transaction(name, mode);
        const result = action(tx.objectStore(name));
        tx.oncomplete = () => resolve(result());
        tx.onabort = () => reject(tx.error);
      });
    } catch { return fallback; }
  }
  return {
    lookup(image, rva, tier) {
      return access("readonly", store => {
        const request = store.get([image, rva, tier]);
        return () => request.result;
      }, undefined, "modules");
    },
    save(record) {
      return access("readwrite", store => {
        store.put(record);
        return () => true;
      }, false, "modules");
    },
    async load(image) {
      const records = await access("readonly", store => {
        const query = store.getAll(IDBKeyRange.bound([image, 0], [image, 0xffffffff]));
        return () => query.result;
      }, []);
      return pulmuHints(records);
    },
    learn(image, rva, cycle, update = false, tier, returnRva, layout, forward) {
      return access("readwrite", store => {
        const prior = store.get([image, rva]);
        prior.onsuccess = () => {
          const n = prior.result?.runs;
          const runs = Number.isSafeInteger(n) && n > 0 ? n + (update ? 0 : 1) : 1;
          store.put({image, rva, runs, tier:tier ?? prior.result?.tier, layout:tier ? layout : prior.result?.layout,
            cycle:forward ? undefined : cycle ?? prior.result?.cycle,
            forward:cycle ? undefined : forward ?? prior.result?.forward,
            returnRva:cycle || forward ? returnRva : prior.result?.returnRva});
        };
        return () => true;
      }, false);
    },
  };
}
