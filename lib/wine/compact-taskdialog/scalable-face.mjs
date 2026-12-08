// Derive transient vector-only data from the SHA-pinned Wine fixture face.
// Omit VDMX strike metrics and its embedded bitmap tables only. Kept table
// contents and glyphs are byte-identical except the standard head adjustment.
import assert from "node:assert/strict";

function checksum(bytes) {
  assert.equal(bytes.length%4,0);
  let value=0;
  for(let i=0;i<bytes.length;i+=4) value=(value+bytes.readUInt32BE(i))>>>0;
  return value;
}

export function scalableFace(input) {
  const omit=new Set(["VDMX","BDF ","EBDT","EBLC"]),seen=new Set(),tables=[];
  assert.equal(input.readUInt32BE(0),0x00010000);
  const count=input.readUInt16BE(4), minimumOffset=12+16*count;
  assert(count>0 && count<=64 && minimumOffset<=input.length);
  for(let i=0;i<count;i++) {
    const start=12+i*16,tag=input.subarray(start,start+4).toString("ascii"),
      offset=input.readUInt32BE(start+8),length=input.readUInt32BE(start+12);
    assert(!seen.has(tag) && offset>=minimumOffset && offset%4===0 && length<=input.length-offset);
    seen.add(tag);
    if(!omit.has(tag)) tables.push({tag,source:input.subarray(offset,offset+length)});
  }
  assert.deepEqual([...omit].filter(tag=>!seen.has(tag)),[]);
  assert(tables.some(table=>table.tag==="head" && table.source.length>=54));
  for(const name of ["cmap","glyf","hmtx","loca","name","OS/2"])
    assert(tables.some(table=>table.tag===name));
  let offset=12+16*tables.length;
  for(const table of tables) {
    table.offset=offset;
    offset+=Math.ceil(table.source.length/4)*4;
  }
  const bytes=Buffer.alloc(offset);
  bytes.writeUInt32BE(0x00010000,0);
  const selector=Math.floor(Math.log2(tables.length)),search=(2**selector)*16;
  bytes.writeUInt16BE(tables.length,4);
  bytes.writeUInt16BE(search,6);
  bytes.writeUInt16BE(selector,8);
  bytes.writeUInt16BE(tables.length*16-search,10);
  let headOffset=0;
  tables.forEach(({tag,source,offset},i)=>{
    const record=12+16*i,len=source.length;
    source.copy(bytes,offset);
    if(tag==="head") { headOffset=offset; bytes.writeUInt32BE(0,offset+8); }
    bytes.write(tag,record,4,"ascii");
    bytes.writeUInt32BE(checksum(bytes.subarray(offset,offset+Math.ceil(len/4)*4)),record+4);
    bytes.writeUInt32BE(offset,record+8);
    bytes.writeUInt32BE(len,record+12);
  });
  assert(headOffset);
  bytes.writeUInt32BE((0xb1b0afba-checksum(bytes))>>>0,headOffset+8);
  assert.equal(checksum(bytes),0xb1b0afba);
  return bytes;
}
