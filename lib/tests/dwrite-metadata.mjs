// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";

// Extend our test font with large tables. Place the symbol encoding beyond
// the first 16 cmap records and a different marker at the end of each table.
function largeTables(source) {
  const tables = new Map();
  for (let i=0; i<source.readUInt16BE(4); i++) {
    const r=12+i*16, offset=source.readUInt32BE(r+8);
    tables.set(source.toString("ascii",r,r+4),source.subarray(offset,offset+source.readUInt32BE(r+12)));
  }
  for (const [i,tag] of ["post","cmap","COLR","CPAL"].entries()) {
    const data=Buffer.alloc(131072);
    if (tag==="post") {
      tables.get(tag).copy(data);
      data.writeUInt32BE(1,12);
    } else if (tag==="cmap") {
      data.writeUInt16BE(17,2);
      data.writeUInt16BE(3,4+16*8);
    }
    data[data.length-1]=0xa0+i;
    tables.set(tag,data);
  }
  const header=12+16*tables.size;
  const bytes=Buffer.alloc([...tables.values()].reduce((n,b)=>n+((b.length+3)&~3),header));
  source.copy(bytes,0,0,12);
  bytes.writeUInt16BE(tables.size,4);
  bytes.writeUInt16BE(16*tables.size-bytes.readUInt16BE(6),10);
  const tags=[...tables.keys()].sort();
  let position=header;
  for (const [tag,data] of tables) {
    const r=12+16*tags.indexOf(tag);
    bytes.write(tag,r,4,"ascii");
    bytes.writeUInt32BE(position,r+8);
    bytes.writeUInt32BE(data.length,r+12);
    data.copy(bytes,position);
    position+=(data.length+3)&~3;
  }
  return bytes;
}

// Put the selected face offset just beyond the first 16 KiB. The faces
// share their directory. TTC table offsets are absolute file positions.
function collection(source) {
  const count=4097, start=12+4*count;
  const bytes=Buffer.alloc(start+source.length);
  bytes.write("ttcf");
  bytes.writeUInt32BE(0x10000,4);
  bytes.writeUInt32BE(count,8);
  for (let i=0;i<count;i++) bytes.writeUInt32BE(start,12+4*i);
  source.copy(bytes,start);
  for (let i=0;i<source.readUInt16BE(4);i++) {
    const r=12+16*i+8;
    bytes.writeUInt32BE(start+source.readUInt32BE(r),start+r);
  }
  return bytes;
}

export function checkDwriteMetadata(run,module,read) {
  const source=largeTables(read("tests/execute-metrics.ttf"));
  const libraries=Object.fromEntries(["kernelbase","gdi32","user32","ucrtbase"].map(name=>
    [name+".dll",read("assets/"+name+".dll")]));
  checkTables(run,module,source,read("tests/dwrite-metadata.exe"),{
    ...libraries,"dwrite.dll":read("assets/directwrite/dwrite.dll")
  });
  const wow64=["wow64host.exe","i386-kernel32.dll","i386-ntdll.dll","i386-advapi32.dll","i386-gdi32.dll",
    "i386-user32.dll","i386-msvcrt.dll","i386-dwrite.dll"];
  checkTables(run,module,source,read("tests/wow64-dwrite.exe"),{
    ...libraries,...Object.fromEntries(wow64.map(name=>[name,read("assets/"+name)]))
  });
  console.log("Wine DirectWrite reads bounded metadata and returns complete tables on i386 and AMD64");
}

// A face format query only needs to know that the glyf extent is valid.
// Put it beyond every metadata read-ahead window to expose accidental reads.
function separateOutlines(source) {
  for (let i=0; i<source.readUInt16BE(4); i++) {
    const r=12+i*16;
    if (source.toString("ascii",r,r+4)!=="glyf") continue;
    const start=source.readUInt32BE(r+8), length=source.readUInt32BE(r+12);
    const offset=source.length+65536, font=Buffer.alloc(offset+length);
    source.copy(font);
    source.copy(font,offset,start,start+length);
    font.writeUInt32BE(offset,r+8);
    return {font,offset};
  }
  throw Error("Missing outline table in test font");
}

function checkTables(run,module,source,program,libraries) {
  const outlines=separateOutlines(source);
  for (const mode of ["Analyze","Metadata","Truncated","Collection","Full","Outlines"]) {
    // The last byte belongs to CPAL. A readable header alone cannot prove
    // that the complete table fits in the file.
    const font=mode==="Truncated" ? source.subarray(0,-1) : mode==="Collection" ? collection(source) :
      mode==="Outlines" ? outlines.font : source;
    const reads=[],handles=new Set();
    let next=0x40000001;
    const exit=run(module,program,()=>{},{libraries,commandLine:mode,hostFiles:true,request(q) {
      switch (q.op) {
        case "libraryOpen": return {status:2};
        case "fileOpen":
          assert.equal(q.path,"C:\\Fixture\\Metadata.ttf");
          handles.add(next+=4);
          return {status:0,values:[next,font.length]};
        case "fileGetSize": return {status:0,values:[font.length,0]};
        case "fileBeginRead":
          assert.ok(handles.has(q.handle));
          assert.ok(q.offset>=0 && q.offset+q.count<=font.length);
          if (mode==="Outlines") assert.ok(q.offset+q.count<=outlines.offset,"format query fetched outlines");
          reads.push(q.count);
          new Uint8Array(q.inline).set(font.subarray(q.offset,q.offset+q.count));
          return {status:0,values:[q.offset,q.count,0,2]};
        case "fileClose": assert.ok(handles.delete(q.handle)); return {status:0};
        case 7: return {status:0,values:[q.timeout]};
        default: throw Error("Unexpected DirectWrite operation "+q.op);
      }
    }});
    assert.equal(exit,42,mode);
    assert.equal(handles.size,0,mode+" closed all streams");
    assert.ok(reads.length);
    if (mode==="Full") assert.equal(reads.filter(n=>n===131072).length,4);
    else assert.ok(Math.max(...reads)<131072,mode+" did not fetch full tables");
  }
}
