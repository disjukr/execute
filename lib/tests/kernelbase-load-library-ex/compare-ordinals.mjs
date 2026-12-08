import assert from "node:assert/strict";
import {readFileSync,readdirSync} from "node:fs";
import {join} from "node:path";
const [baseline,candidate]=process.argv.slice(2).map(dir=>join(dir,"assets"));
function triples(b) {
  const u=i=>b.readUInt32LE(i), v=i=>b.readUInt16LE(i);
  const coff=u(60), opt=coff+24, sections=[];
  assert.equal(v(0),0x5a4d);
  assert.equal(u(coff),0x4550);
  assert.ok([0x20b,0x10b].includes(v(opt)));
  for(let i=0;i<v(coff+6);++i) {
    const p=opt+v(coff+20)+40*i;
    sections.push({rva:u(p+12),length:u(p+16),offset:u(p+20)});
  }
  const datadir=opt+(v(opt)===0x20b ? 112 : 96), directory=u(datadir), directorySize=u(datadir+4);
  if (!directory) return [];
  const off=rva=>{
    const hit=sections.find(s=>rva>=s.rva && rva-s.rva<s.length);
    assert.ok(hit,"Unmapped PE RVA "+rva.toString(16));
    return hit.offset+rva-hit.rva;
  };
  function str(rva) {
    const p=off(rva), end=b.indexOf(0,p);
    assert.ok(end>p);
    return b.toString("ascii",p,end);
  }
  const d=off(directory), base=u(d+16), length=u(d+20), count=u(d+24);
  const names=new Map();
  for(let i=0;i<count;i++) {
    const slot=v(off(u(d+36))+2*i), name=str(u(off(u(d+32))+4*i));
    assert.ok(slot<length);
    const values=names.get(slot)??[];
    values.push(name);
    names.set(slot,values);
  }
  const addresses=off(u(d+28)), result=[];
  for(let i=0;i<length;i++) {
    const rva=u(addresses+i*4);
    if (!rva) { assert.ok(!names.has(i)); continue; }
    const kind=rva>=directory && rva-directory<directorySize ? str(rva) : "code";
    for (const name of (names.get(i)?.sort()??[null])) result.push([base+i,name,kind]);
  }
  return result;
}
function builtin(dir) {
  const module=new WebAssembly.Module(readFileSync(join(dir,"process.wasm")));
  const browser={memory:new WebAssembly.Memory({address:"i64",initial:256n,maximum:262144n,shared:true})};
  for (const {name,kind,module:namespace} of WebAssembly.Module.imports(module)) {
    assert.equal(namespace,"browser");
    if(kind==="function") browser[name]=()=>{throw Error("Unexpected runtime callback: "+name);};
  }
  const {exports:e}=new WebAssembly.Instance(module,{browser});
  e.initializeProcessMemory();
  const all=[];
  for(let i=0;i<128;i++) {
    const begin=Number(e.builtinImage(i)), size=e.builtinSize(i);
    if (!begin && !size) return all;
    assert.ok(begin&&size);
    all.push(triples(Buffer.from(new Uint8Array(e.memory.buffer,begin,size))));
  }
  throw Error("Unexpected built-in table");
}
const pick=dir=>readdirSync(dir).filter(name=>/\.(exe|dll)$/.test(name)).sort();
assert.deepEqual(pick(baseline),pick(candidate),"ordinary file-backed PE inventory changed");
let count=0;
for(const name of pick(baseline)) {
  const before=triples(readFileSync(join(baseline,name))), after=triples(readFileSync(join(candidate,name)));
  const expected = /^kernelbase(?:-\d+)?\.dll$/.test(name) ? [...before,[74,"LoadLibraryExW","code"]] : before;
  assert.deepEqual(after,expected,name);
  count+=before.length;
  console.log(name,`${before.length}/${after.length} ordinal/name/forwarder triples (including NONAME)`);
}
const a=builtin(baseline), b=builtin(candidate);
assert.equal(a.length,b.length);
for(let i=0;i<a.length;i++) {
  assert.deepEqual(a[i],b[i],"guest builtin table slot "+i);
  console.log("Guest embedded PE slot",i,`${a[i].length}/${a[i].length} ordinal/name/forwarder triples`);
  count+=a[i].length;
}
console.log(`${count} total exact triples; only KernelBase #74 added; older slots and forwarders unchanged.`);
