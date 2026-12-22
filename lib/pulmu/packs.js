// SPDX-License-Identifier: GPL-2.0-or-later
// Per process group. The manifest lives in the server worker, not in
// guest files or guest-controlled cache records. Misses are recoverable.
export function createPulmuPacks({files, images}, fetchAsset = name => fetch(name), onLoad) {
  const loading = new Map();
  async function read(index, extra) {
    const {name, digest, size} = files[index];
    const start = onLoad && performance.now();
    const response = await fetchAsset(name);
    if (!response.ok) return;
    const compressed = await response.arrayBuffer();
    const hash = new Uint8Array(await crypto.subtle.digest("SHA-256",compressed));
    if (hash.some((v,i) => v !== digest[i])) return;
    const stream = new Response(compressed).body.pipeThrough(new DecompressionStream("gzip"));
    const buffer = await new Response(stream).arrayBuffer();
    if (buffer.byteLength !== size) return;
    const table = new DataView(buffer);
    const magic = table.getUint32(0,true);
    // Training can still read older standalone PLM2 files.
    if (extra ? magic !== 0x03584c50 : magic !== 0x034d4c50 && magic !== 0x024d4c50) return;
    onLoad?.({kind:"pulmuPack",name,extra,compressed:compressed.byteLength,size,elapsed:performance.now()-start});
    return {table, modules:new Map()};
  }

  function load(index, extra = false) {
    if (!loading.has(index)) loading.set(index,read(index,extra).catch(() => undefined));
    return loading.get(index);
  }

  function range(key,rva) {
    // The last span in a shard can overlap an entry in the next one.
    return images[key]?.findLast(([start,end]) => start <= rva && rva < end);
  }

  async function find(key,rva,inside = false) {
    const rangeInfo = range(key,rva);
    if (!rangeInfo) return;
    const [,,index,first,count] = rangeInfo;
    const pack = await load(index);
    if (!pack) return;
    const {table} = pack;
    const word = (row,field) => table.getUint32(first + 24*row + 4*field,true);
    let lo = 0, hi = count;
    while (lo < hi) {
      const mid = (lo+hi) >>> 1;
      if (word(mid,0) <= rva) lo = mid+1;
      else hi = mid;
    }
    if (!lo) return;
    const row = lo-1;
    const start = word(row,0), span = word(row,1);
    if (rva !== start && (!inside || rva >= start+span)) return;
    const offset = word(row,2), length = word(row,3);
    const body = offset >>> 31 ? await load(files[index].extra,true) : pack;
    if (!body) return;
    const pos = offset & 0x7fffffff;
    const {table:{buffer}, modules} = body;
    const source = new Uint8Array(buffer,pos,span);
    return {
      rva:start, source, foldedLoops:word(row,4) & 0x7fffffff, unrolledLoops:word(row,5),
      linked:!!(word(row,4) >>> 31),
      compile() {
        let module = modules.get(pos);
        if (!module) {
          module = WebAssembly.compile(new Uint8Array(buffer,pos+span,length));
          modules.set(pos,module);
        }
        return module;
      },
    };
  }
  return {keys:Object.keys(images), range, find};
}
