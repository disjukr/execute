import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
import {fixtureRegistry,folder,registryExpected,statExpected,statModes} from "./provider.mjs";

const [, , runtime, fixture, prior]=process.argv;
assert(runtime && fixture && prior,"usage: node check.mjs RUNTIME FIXTURE PRIOR_RUNTIME");
const read=name=>readFileSync(join(runtime,"assets",name));
const wasm=new WebAssembly.Module(read("process.wasm"));
const run=runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"].map(read).join("\n")+"\nrunExecutable");
const app=readFileSync(join(fixture,"probe.exe"));
const kernelbase=read("kernelbase.dll"), ordinary=readFileSync(join(prior,"assets","shell32.dll"));
const shell=read("shell32.dll");

const shellLibraries=selected=>({"kernelbase.dll":kernelbase,"shell32.dll":selected});
assert.throws(()=>run(wasm,app,()=>{},{libraries:shellLibraries(ordinary)}), /Missing export #850 in shell32\.dll/i);
assert.equal(run(wasm,app,()=>{},{libraries:shellLibraries(shell),commandLine:"probe.exe 0"}),42,
  "AMD64 pointer relations and unconfigured scope");
const stats=[], registry=fixtureRegistry();
const received=run(wasm,app,()=>{},{
  libraries:shellLibraries(shell),commandLine:"probe.exe 1",registryProvider:true,
  request(req) {
    if(req.op==="libraryOpen")return {status:2};
    if(req.op===7)return {status:0,values:[req.timeout]};
    if(typeof req.op==="string" && req.op.startsWith("registry"))return registry.request(1,req);
    assert.deepEqual(req,{op:"guestStat",path:folder});
    const kind=statModes[stats.length];
    assert(kind);
    stats.push([req.path,kind]);
    return {status:{present:0,missing:0x80070002,denied:0x80070005}[kind]};
  },
});
assert.equal(received,42,"AMD64 physical CSIDLs");
assert.deepEqual(stats,statExpected);
assert.deepEqual(registry.events,registryExpected);
assert.deepEqual(registry.violations,[]);
assert.equal(registry.handles.size,0);
console.log(JSON.stringify({node:[42,received],ordinary:"ordinal-missing",stats,registry:registry.events}));

// AMD64 export and eager IAT comparison, preserving every old named and
// ordinal-only entry; normalize no guesses about actual Windows binaries.
function tables(pe) {
  const u16=i=>pe.readUInt16LE(i),u32=i=>pe.readUInt32LE(i);
  const nt=u32(60),opt=nt+24,sections=opt+u16(nt+20);
  assert.equal(u32(nt),0x4550);assert.equal(u16(nt+4),0x8664);assert.equal(u16(opt),0x20b);
  function off(r){
    for(let i=0;i<u16(nt+6);i++){
      const row=sections+i*40, start=u32(row+12);
      if(r>=start && r-start<u32(row+16)) return u32(row+20)+r-start;
    }
    throw Error("Unmapped PE RVA "+r);
  }
  function str(r){const i=off(r);return pe.toString("ascii",i,pe.indexOf(0,i));}
  const dir=opt+112, byOrdinal=new Map();
  if(u32(dir)) {
    const exp=off(u32(dir)), functions=off(u32(exp+28)), base=u32(exp+16);
    for(let i=0;i<u32(exp+20);i++){
      const r=u32(functions+4*i);
      if(r)byOrdinal.set(base+i,{names:[],forward:r>=u32(dir)&&r-u32(dir)<u32(dir+4)?str(r):null});
    }
    const names=off(u32(exp+32)), indices=off(u32(exp+36));
    for(let i=0;i<u32(exp+24);i++)
      byOrdinal.get(base+u16(indices+2*i)).names.push(str(u32(names+4*i)));
  }
  const imports=new Map();
  for(let d=off(u32(dir+8));u32(d+12);d+=20){
    const entries=[];
    for(let p=off(u32(d)||u32(d+16));;p+=8){
      const v=pe.readBigUInt64LE(p); if(!v)break;
      entries.push(v>>63n?"#"+(v&65535n):str(Number(v)+2));
    }
    imports.set(str(u32(d+12)).toLowerCase(),entries.sort());
  }
  return {byOrdinal,imports};
}
const old=tables(ordinary), variant=tables(shell), consumer=tables(app);
assert.deepEqual(variant.byOrdinal.get(850),{names:[],forward:null});
variant.byOrdinal.delete(850);
assert.deepEqual(variant.byOrdinal,old.byOrdinal);
const ntdll=old.imports.get("ntdll.dll");
assert.ok(ntdll && !ntdll.includes("RtlCompareUnicodeStrings"));
old.imports.set("ntdll.dll",[...ntdll,"RtlCompareUnicodeStrings"].sort());
assert.deepEqual(variant.imports,old.imports);
assert.deepEqual(consumer.imports.get("shell32.dll"),["#850","SHGetFolderPathW"]);
console.log("AMD64 PE: one additional unnamed Shell32 ordinal and RtlCompareUnicodeStrings within the existing NTDLL dependency.");
