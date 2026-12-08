import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {variants} from "./cases.mjs";
const [runtime,candidate]=process.argv.slice(2);
if(!runtime||!candidate)throw Error("usage: check-abi.mjs OLD_RUNTIME CANDIDATE_PES");
function inspect(pe){
  const h=pe.readUInt32LE(60),o=h+24,s=o+pe.readUInt16LE(h+20),n=pe.readUInt16LE(h+6);
  assert.equal(pe.toString("ascii",h,h+4),"PE\0\0");
  assert.equal(pe.readUInt16LE(h+4),0x8664);
  assert.equal(pe.readUInt16LE(o),0x20b);
  const offset=rva=>{
    for(let i=0;i<n;++i){
      const a=s+i*40,v=pe.readUInt32LE(a+12),l=pe.readUInt32LE(a+16);
      if(rva>=v&&rva-v<l)return pe.readUInt32LE(a+20)+rva-v;
    }
    throw Error("Missing file-backed RVA: "+rva.toString(16));
  };
  const str=rva=>{const a=offset(rva),b=pe.indexOf(0,a);assert(b>=a);return pe.toString("ascii",a,b);};
  const er=pe.readUInt32LE(o+112),sz=pe.readUInt32LE(o+116),e=offset(er);
  const base=pe.readUInt32LE(e+16),func=pe.readUInt32LE(e+20),names=pe.readUInt32LE(e+24),
    at=offset(pe.readUInt32LE(e+28)),nt=offset(pe.readUInt32LE(e+32)),ord=offset(pe.readUInt32LE(e+36));
  const list=Array.from({length:func},(_,i)=>({ordinal:base+i,names:[],address:pe.readUInt32LE(at+i*4)}));
  for(let i=0;i<names;++i)list[pe.readUInt16LE(ord+i*2)].names.push(str(pe.readUInt32LE(nt+i*4)));
  return list.filter(e=>e.address).map(({ordinal,names,address})=>({ordinal,names:names.sort(),
    forward:address>=er&&address-er<sz?str(address):null}));
}
for(const dll of variants) {
  const old=inspect(readFileSync(join(runtime,"assets",dll)));
  const fresh=inspect(readFileSync(join(candidate,dll)));
  assert(old.every(e=>e.ordinal<89));
  assert.deepEqual(fresh,[...old,{ordinal:89,names:["GetFullPathNameW"],forward:null}]);
  console.log(JSON.stringify({dll,preserved:old.length,added:"GetFullPathNameW @89"}));
}
