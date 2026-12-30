// SPDX-License-Identifier: MIT
import {execFileSync} from "node:child_process";
import {join} from "node:path";
import {PageSpace, READ, WRITE} from "../runtime/js/paged.mjs";

let adapter,adapterBytes;
function cachedLookup(memory, part, tags, locks, lookup, variant) {
  if (part.map.size>256) throw Error("Too many mappings for a recording");
  adapterBytes ??= execFileSync("wat2wasm",[
    join(import.meta.dirname,"replay-cache.wat"),"--enable-memory64","--enable-threads",
    "--enable-tail-call","-o","-",
  ]);
  const active=variant ? variant.adapter(adapterBytes) : (adapter??=new WebAssembly.Module(adapterBytes));
  const {page,allow}=new WebAssembly.Instance(active,{env:{memory,tags:BigInt(tags),locks,lookup}}).exports;
  for(const [va,{cache}] of part.map) if (cache & 3) allow(va,BigInt(cache & 3));
  return page;
}

// The trace records access kinds separately from the mapping's
// cached read/write bits. An in-place ADD can record only WRITE.
export function replayRights({rights,cache}) {
  return rights | (cache & 3);
}

// Leave the first 64 KiB for the CPU frame, translation tags and 256
// versioned stripes. Reserve the optional 4 MiB index only for PE32.
// Rebuild every host address. Guest aliases share one backing page.
export function memoryFor(module, part, longMode, mode, trace, variant) {
  const mappings = Array.from(part.map.values());
  const cached = mode !== "checked";
  const direct = cached && !longMode && mappings.some(m => m.cache === 7);
  const start = 65536 + (direct ? 4*1024*1024 : 0);
  const maximum = BigInt(start / 65536 + Math.ceil(part.pages.length / 16));
  if (variant && maximum>=65536n) throw Error("Physical width replay needs a sub-4 GiB arena");
  const memory = new WebAssembly.Memory(variant?.low ?
    {initial:Number(maximum),maximum:Number(maximum),shared:true} :
    {initial:maximum,maximum,shared:true,address:"i64"});
  const space = new PageSpace(module,memory);
  const physical = i => start + i * 4096;
  const pages = part.pages.map((_,i) => Buffer.from(memory.buffer,physical(i),4096));
  const low = direct && new Uint32Array(memory.buffer,65536,1<<20);
  for (const [va,row] of part.map) {
    const {index,cache}=row;
    space.map(va,BigInt(physical(index)),replayRights(row));
    if (low && cache === 7) low[Number(va >> 12n)] = physical(index) >>> 12;
  }
  const config = {space,maximum,lock:4096n,lockMask:255n*64n,versionedLocks:true,longMode};
  space.epochAddress = 20480n;
  new BigUint64Array(memory.buffer,20480,1)[0] = space.epoch();
  space.mappingEpoch = () => 1n;
  space.codeCurrent = va => !!part.map.get(BigInt.asUintN(64,va))?.immutable;
  const calls = {read:0,write:0,fetch:0,walks:0};
  const page = space.page;
  if (cached) {
    // Only validation enters JS on misses. The timed CPU calls the
    // same Wasm page walker as checked mode, behind the data tags.
    space.tagOffset = 2048;
    const lookup = !trace ? page : (va,access) => {
      if (access === READ || access === WRITE) ++calls.walks;
      return page(va,access);
    };
    space.page = cachedLookup(memory,part,space.tagOffset,config.lock,lookup,variant);
    if (low) space.lowPages = () => 65536n;
    // A single reader is eligible for the dispatcher's exclusive lease.
    // With two readers every access follows the synchronized path.
    new Int32Array(memory.buffer,20544,2)[0] = mode === "exclusive" ? 1 : 2;
    space.bindCpuLease = use => use(20544n,1);
  }
  if (trace) {
    const lookup = space.page;
    space.page = (va,access) => {
      if (access === READ) ++calls.read;
      else if (access === WRITE) ++calls.write;
      else ++calls.fetch;
      if (!cached && (access === READ || access === WRITE)) ++calls.walks;
      return lookup(va,access);
    };
  }
  return {config,pages,calls};
}
