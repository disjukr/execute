/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";

const [baseline,candidate]=process.argv.slice(2);
if(!baseline||!candidate) throw Error("Usage: check-exports.mjs BASELINE_RUNTIME CANDIDATE_RUNTIME");
function exported(pe) {
  assert.equal(pe.toString("ascii",0,2),"MZ");
  const header=pe.readUInt32LE(0x3c), optional=header+24, count=pe.readUInt16LE(header+6);
  assert.equal(pe.toString("ascii",header,header+4),"PE\0\0");
  assert.equal(pe.readUInt16LE(optional),0x20b);
  const firstSection=optional+pe.readUInt16LE(header+20);
  function offset(rva) {
    for(let i=0;i<count;i++){
      const section=firstSection+40*i, start=pe.readUInt32LE(section+12);
      if(rva>=start && rva-start<pe.readUInt32LE(section+16))
        return pe.readUInt32LE(section+20)+rva-start;
    }
    throw Error("Export RVA unavailable: "+rva);
  }
  function cstring(rva) {
    const begin=offset(rva), end=pe.indexOf(0,begin);
    assert.ok(end>begin);
    return pe.toString("ascii",begin,end);
  }
  const exportRva=pe.readUInt32LE(optional+112), size=pe.readUInt32LE(optional+116), exp=offset(exportRva);
  const base=pe.readUInt32LE(exp+16), funcs=pe.readUInt32LE(exp+20), names=pe.readUInt32LE(exp+24);
  const f=offset(pe.readUInt32LE(exp+28)), n=offset(pe.readUInt32LE(exp+32)), o=offset(pe.readUInt32LE(exp+36));
  const out=new Map();
  for(let i=0;i<funcs;i++){
    const addr=pe.readUInt32LE(f+4*i);
    if(addr) out.set(base+i,{names:[],forward:addr>=exportRva&&addr-exportRva<size?cstring(addr):null});
  }
  for(let i=0;i<names;i++){
    const entry=out.get(base+pe.readUInt16LE(o+2*i));
    assert.ok(entry);
    entry.names.push(cstring(pe.readUInt32LE(n+4*i)));
  }
  return out;
}
for(const suffix of ["","-936","-949","-950"]){
  const file="kernelbase"+suffix+".dll";
  const before=exported(readFileSync(join(baseline,"assets",file)));
  const after=exported(readFileSync(join(candidate,"assets",file)));
  assert.equal(before.size,85);
  assert.deepEqual(after.get(87),{names:["SystemTimeToFileTime"],forward:null});
  after.delete(87);
  assert.deepEqual(after,before);
}
assert.deepEqual(readFileSync(join(candidate,"assets","process.wasm")),readFileSync(join(baseline,"assets","process.wasm")));
console.log("All 85 baseline ordinal/name/forward triples preserved in all four KernelBase variants; only own code export #87 added; process.wasm unchanged.");
