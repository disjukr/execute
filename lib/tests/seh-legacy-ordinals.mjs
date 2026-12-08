/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";

const [baseline,candidate]=process.argv.slice(2);
if (!baseline || !candidate) throw Error("Usage: check.mjs BASE_RUNTIME CANDIDATE_RUNTIME");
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

const a=readFileSync(join(baseline,"assets/process.wasm")), b=readFileSync(join(candidate,"assets/process.wasm"));
const check=(name,old,now,expected,append)=>{
  assert.equal(old.length,expected,name+" baseline entries");
  assert.deepEqual(now,[...old,...append],name+" exact legacy name/ordinal/forwarder triples plus assigned additions");
  console.log(name+": "+expected+" unchanged; "+append.length+" assigned additions");
};
check("Kernel32",ordinalTriples(builtin(a,1)),ordinalTriples(builtin(b,1)),65,[
  [66,"GetCurrentThread","code"],[67,"GetCurrentProcess","code"],
  [68,"RaiseException","kernelbase.RaiseException"],
  [69,"SetUnhandledExceptionFilter","kernelbase.SetUnhandledExceptionFilter"],
  [70,"UnhandledExceptionFilter","kernelbase.UnhandledExceptionFilter"],
]);
check("NTDLL",ordinalTriples(builtin(a,2)),ordinalTriples(builtin(b,2)),221,[
  [222,"RtlRaiseException","code"],
]);
for (const dll of variants)
  check(dll,ordinalTriples(readFileSync(join(baseline,"assets",dll))),
    ordinalTriples(readFileSync(join(candidate,"assets",dll))),68,[
      [69,"RaiseException","code"],[70,"SetUnhandledExceptionFilter","code"],
      [71,"UnhandledExceptionFilter","code"],
    ]);
