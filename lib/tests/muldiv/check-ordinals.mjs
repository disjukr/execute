/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";

const [baseline,candidate]=process.argv.slice(2);
if (!baseline || !candidate) throw Error("Usage: check-ordinals.mjs BASE_RUNTIME CANDIDATE_RUNTIME");
const variants=["kernelbase.dll","kernelbase-936.dll","kernelbase-949.dll","kernelbase-950.dll"];

function builtin(bytes,index) {
  const module=new WebAssembly.Module(bytes);
  const browser={memory:new WebAssembly.Memory({address:"i64",initial:256n,maximum:262144n,shared:true})};
  for (const {name,kind,module:namespace} of WebAssembly.Module.imports(module)) {
    assert.equal(namespace,"browser");
    if (kind==="function") browser[name]=()=>{throw Error("Unexpected runtime callback: "+name);};
  }
  const {exports:e}=new WebAssembly.Instance(module,{browser});
  e.initializeProcessMemory();
  const begin=Number(e.builtinImage(index)), length=e.builtinSize(index);
  assert(begin && length,"Expected bundled AMD64 PE");
  return Buffer.from(new Uint8Array(e.memory.buffer,begin,length));
}

function ordinalTriples(b) {
  const u=i=>b.readUInt32LE(i), v=i=>b.readUInt16LE(i);
  const pe=u(60), opt=pe+24, sections=[];
  assert(v(0)===0x5a4d && u(pe)===0x4550 && v(pe+4)===0x8664 && v(opt)===0x20b,"Expected AMD64 PE");
  for (let i=0;i<v(pe+6);++i) {
    const s=opt+v(pe+20)+40*i;
    sections.push({va:u(s+12),len:u(s+16),file:u(s+20)});
  }
  const dir=u(opt+112), size=u(opt+116);
  const off=r=>{
    const s=sections.find(s=>r>=s.va && r-s.va<s.len);
    if (!s) throw Error("Unmapped export RVA "+r.toString(16));
    return s.file+r-s.va;
  };
  const str=r=>{
    const a=off(r), end=b.indexOf(0,a);
    if (end<a) throw Error("Unterminated PE export string");
    return b.toString("ascii",a,end);
  };
  const e=off(dir), base=u(e+16), functions=u(e+20), count=u(e+24);
  const funcs=off(u(e+28)), names=off(u(e+32)), ords=off(u(e+36)), rows=[];
  for (let i=0;i<count;++i) {
    const slot=v(ords+2*i), name=str(u(names+4*i));
    assert(slot<functions,"Ordinal outside the function table");
    const address=u(funcs+4*slot);
    rows.push([base+slot,name,address>=dir && address-dir<size ? str(address) : "code"]);
  }
  return rows.sort((x,y)=>x[0]-y[0]);
}

function entries(runtime) {
  const asset = name => readFileSync(join(runtime,"assets",name));
  const process = asset("process.wasm");
  return [
    ["kernel32.dll", ordinalTriples(builtin(process,1)), [73,"MulDiv","kernelbase.MulDiv"]],
    ["ntdll.dll", ordinalTriples(builtin(process,2))],
    ...variants.map(name => [name,ordinalTriples(asset(name)),[75,"MulDiv","code"]]),
    ["process-services.js",asset("process-services.js")],
  ];
}
const old = entries(baseline), newer = entries(candidate);
for (let i = 0; i < old.length; ++i) {
  const [name, rows, append] = old[i];
  assert.equal(newer[i][0],name);
  assert.deepEqual(newer[i][1], append ? [...rows,append] : rows,name);
  console.log(name + ": " + (append
    ? "all " + rows.length + " prior export triples unchanged, appended " + append.join(":")
    : "unchanged"));
}
