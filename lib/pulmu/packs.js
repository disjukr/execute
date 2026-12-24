// SPDX-License-Identifier: MIT
// Per process group. The manifest lives in the server worker, not in
// guest files or guest-controlled cache records. Misses are recoverable.
export function createPulmuPacks({files, images}, fetchAsset = (name,options) => fetch(name,options), onLoad) {
  const loading = new Map();
  async function checked(bytes, digest) {
    const hash = new Uint8Array(await crypto.subtle.digest("SHA-256",bytes));
    return hash.every((v,i) => v === digest[i]);
  }

  function chunkAt(table, pos) {
    if (table.getUint32(0,true) !== 0x044d4c50) return;
    const end = table.byteLength-4;
    const count = table.getUint32(end,true), start = end-count*48;
    // Each decoded body belongs to the last member starting at or
    // before its virtual offset in the supplemental file.
    let lo = 0, hi = count;
    while (lo+1 < hi) {
      const mid = (lo+hi) >>> 1;
      if (table.getUint32(start+mid*48,true) <= pos) lo = mid;
      else hi = mid;
    }
    const row = start+lo*48;
    return {
      base:table.getUint32(row,true), start:table.getUint32(row+4,true),
      length:table.getUint32(row+8,true),size:table.getUint32(row+12,true),
      digest:new Uint8Array(table.buffer,row+16,32),
    };
  }

  async function read(index, parent, chunk) {
    const file = files[index], {name} = file;
    const {size,digest} = chunk ?? file;
    const start = onLoad && performance.now();
    let received = 0;
    async function request() {
      const end = chunk && chunk.start+chunk.length-1;
      const response = await fetchAsset(name,chunk && {headers:{Range:"bytes="+chunk.start+"-"+end}});
      if (!response.ok) return;
      if (response.status === 206 && (!chunk ||
          response.headers.get("Content-Range") !== "bytes "+chunk.start+"-"+end+"/"+file.compressed)) return;
      const bytes = await response.arrayBuffer();
      received = bytes.byteLength;
      if (!chunk || response.status === 206) return bytes;
      // A static server may ignore Range. Authenticate its full response
      // once, then decompress only the members the guest actually uses.
      if (!await checked(bytes,file.digest)) return;
      parent.full = bytes;
      return bytes.slice(chunk.start,end+1);
    }
    let compressed;
    if (chunk && parent.first) {
      // Do not issue several full-file reads while discovering Range support.
      await parent.first;
      compressed = parent.full ? parent.full.slice(chunk.start,chunk.start+chunk.length) : await request();
    } else {
      const pending = request();
      if (chunk) parent.first = pending.then(() => {},() => {});
      compressed = await pending;
    }
    if (!compressed || (chunk && compressed.byteLength !== chunk.length) || !await checked(compressed,digest)) return;
    const stream = new Response(compressed).body.pipeThrough(new DecompressionStream("gzip"));
    const buffer = await new Response(stream).arrayBuffer();
    if (buffer.byteLength !== size) return;
    const table = new DataView(buffer);
    const magic = table.getUint32(0,true);
    // Training can still read older standalone PLM2 and paired PLM3 files.
    if (parent ? magic !== 0x03584c50 : ![0x024d4c50,0x034d4c50,0x044d4c50].includes(magic)) return;
    onLoad?.({kind:"pulmuPack",name,extra:!!parent,compressed:received,size,elapsed:performance.now()-start});
    return {table, modules:new Map()};
  }

  function load(index, parent, chunk) {
    const key = chunk ? index+":"+chunk.start : index;
    if (!loading.has(key)) loading.set(key,read(index,parent,chunk).catch(() => undefined));
    return loading.get(key);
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
    let row = lo-1;
    // A short interior translation can end before the enclosing body.
    // For a hot block prefer the closest covering entry. No snapshot
    // can reach beyond 4096 bytes from its start.
    if (inside) {
      while (rva >= word(row,0)+word(row,1)) {
        if (!row || rva-word(row,0) >= 4096) return;
        --row;
      }
    } else if (rva !== word(row,0)) return;
    const start = word(row,0), span = word(row,1);
    const offset = word(row,2), length = word(row,3);
    const chunk = offset >>> 31 ? chunkAt(table,offset & 0x7fffffff) : undefined;
    const body = offset >>> 31 ? await load(files[index].extra,pack,chunk) : pack;
    if (!body) return;
    const pos = (offset & 0x7fffffff) - (chunk?.base ?? 0);
    const {table:{buffer}, modules} = body;
    const source = new Uint8Array(buffer,pos,span);
    return {
      rva:start, source, foldedLoops:word(row,4) & 0x7fffffff, unrolledLoops:word(row,5),
      linked:!!(word(row,4) >>> 31), wasmBytes:length,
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
