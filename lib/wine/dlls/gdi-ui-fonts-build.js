import {readFileSync, writeFileSync} from "node:fs";
import {join} from "node:path";

function checksum(bytes) {
  let sum=0;
  for (let i=0;i<bytes.length;i+=4) sum=(sum+bytes.readUInt32BE(i))>>>0;
  return sum;
}

function scalableUIFace(wine, name) {
  // This renderer uses Wine Tahoma's scalable outlines. Keep the real glyphs,
  // names and metrics, and omit bitmap strikes and their device metrics.
  const font=readFileSync(join(wine,"fonts",name));
  const excluded=new Set(["BDF ","EBDT","EBLC","EBSC","VDMX"]);
  if (font.readUInt32BE(0)!==0x10000) throw Error("Expected Wine Tahoma TrueType font");
  const tables=[];
  for (let i=0;i<font.readUInt16BE(4);++i) {
    const row=12+16*i;
    const tag=font.toString("ascii",row,row+4);
    const offset=font.readUInt32BE(row+8), size=font.readUInt32BE(row+12);
    if (offset>font.length || size>font.length-offset) throw Error("Invalid Wine font table "+tag);
    if (!excluded.has(tag)) tables.push({tag,size,data:font.subarray(offset,offset+size)});
  }
  const count=tables.length;
  const searchExponent=Math.floor(Math.log2(count));
  let size=12+16*count;
  for (const table of tables) {
    table.offset=size;
    size+=Math.ceil(table.size/4)*4;
  }
  const output=Buffer.alloc(size);
  output.writeUInt32BE(0x10000,0);
  output.writeUInt16BE(count,4);
  output.writeUInt16BE(16*2**searchExponent,6);
  output.writeUInt16BE(searchExponent,8);
  output.writeUInt16BE(16*(count-2**searchExponent),10);
  let head;
  for (const [i,table] of tables.entries()) {
    const row=12+16*i;
    output.write(table.tag,row,4,"ascii");
    output.writeUInt32BE(table.offset,row+8);
    output.writeUInt32BE(table.size,row+12);
    table.data.copy(output,table.offset);
    if (table.tag==="head") {
      if (table.size<54) throw Error("Invalid Wine font head");
      head=table.offset;
      output.writeUInt32BE(0,head+8);
    }
    const padded=output.subarray(table.offset,table.offset+Math.ceil(table.size/4)*4);
    output.writeUInt32BE(checksum(padded),row+4);
  }
  if (!head) throw Error("Missing Wine font head");
  output.writeUInt32BE((0xb1b0afba-checksum(output))>>>0,head+8);
  return output;
}

export function writeUIFonts(wine, work) {
  const faces=["tahoma.ttf","tahomabd.ttf"];
  const entries=faces.map((name,i)=>{
    writeFileSync(join(work,name),scalableUIFace(wine,name));
    return (17201+i)+' RCDATA "'+name+'"';
  });
  writeFileSync(join(work,"ui-fonts.rc"),entries.join("\n")+"\n");
}
