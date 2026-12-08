import assert from "node:assert/strict";

// Compare the two known generated PE images, ignoring addresses, layout and
// timestamps. Include ordinal-only exports and every ordinary import.
function contract(bytes) {
  const dv=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
  const u16=i=>dv.getUint16(i,true),u32=i=>dv.getUint32(i,true);
  const nt=u32(60),opt=nt+24;
  assert.equal(u32(nt),0x4550);
  assert.equal(u16(nt+4),0x8664);
  assert.equal(u16(opt),0x20b);
  const table=opt+u16(nt+20),count=u16(nt+6);
  function offset(rva) {
    for (let i=0;i<count;++i) {
      const sec=table+i*40,start=u32(sec+12),size=u32(sec+16);
      if (rva>=start && rva-start<size) return u32(sec+20)+rva-start;
    }
    throw Error("Unexpected RVA "+rva.toString(16));
  }
  function str(rva) {
    const start=offset(rva),end=bytes.indexOf(0,start);
    assert.ok(end>=start);
    return bytes.toString("ascii",start,end);
  }
  const dir=opt+112,exp=offset(u32(dir)),exports=new Map();
  const base=u32(exp+16),functions=offset(u32(exp+28));
  for (let i=0;i<u32(exp+20);++i)
    if (u32(functions+4*i)) exports.set(base+i,[]);
  const names=offset(u32(exp+32)),indices=offset(u32(exp+36));
  for (let i=0;i<u32(exp+24);++i) exports.get(base+u16(indices+2*i)).push(str(u32(names+4*i)));
  for (const list of exports.values()) list.sort();
  const imports=new Map();
  for (let d=offset(u32(dir+8));u32(d+12);d+=20) {
    const entries=[];
    for (let i=offset(u32(d)||u32(d+16));;i+=8) {
      const x=dv.getBigUint64(i,true);
      if (!x) break;
      entries.push(x>>63n ? "#"+(x&0xffffn) : str(Number(x)+2));
    }
    const name=str(u32(d+12));
    imports.set(name,entries.sort());
  }
  return {exports,imports,delay:u32(dir+13*8)};
}
export function assertAugmentation(normal,withAssociation,{combined=false}={}) {
  const old=contract(normal),next=contract(withAssociation);
  assert.equal(old.exports.has(778),false);
  assert.deepEqual(next.exports.get(778),[],"Ordinal #778 must be NONAME, like Windows");
  next.exports.delete(778);
  assert.deepEqual(next.exports.get(317),["SHAddDefaultPropertiesByExt"]);
  next.exports.delete(317);
  for (const [ordinal,names] of [[71,["Shell_GetImageLists"]],[903,[]],[2085,["ExecuteTestRetireShellImageLists"]]]) {
    assert.equal(old.exports.has(ordinal),false);
    if (combined) {
      assert.deepEqual(next.exports.get(ordinal),names,"Unexpected combined export #"+ordinal);
      next.exports.delete(ordinal);
    } else assert.equal(next.exports.has(ordinal),false);
  }
  assert.deepEqual(next.exports,old.exports,"Every standard named and ordinal-only export remains");
  old.imports.set("kernel32.dll",[...old.imports.get("kernel32.dll"),"LoadLibraryW"].sort());
  assert.deepEqual(next.imports,old.imports,"No new DLL or eager Propsys import");
  assert.equal(next.delay,old.delay);
}

export function assertStorageRecentAugmentation(association,withRecent,{imageLists=false}={}) {
  const old=contract(association),next=contract(withRecent);
  assert.equal(old.exports.has(903),false);
  assert.deepEqual(next.exports.get(903),[],"Ordinal #903 is diagnostic-only and must be NONAME");
  next.exports.delete(903);
  if (imageLists) {
    assert.deepEqual(next.exports.get(71),["Shell_GetImageLists"]);
    assert.deepEqual(next.exports.get(2085),["ExecuteTestRetireShellImageLists"]);
    next.exports.delete(71);
    next.exports.delete(2085);
  }
  assert.deepEqual(next.exports,old.exports);
  assert.deepEqual(next.imports,old.imports,"No new dependency or additional native call import");
  assert.equal(next.delay,old.delay);
}
