import {createHash} from "node:crypto";
import {readFileSync,writeFileSync} from "node:fs";
import {join} from "node:path";

export const wineSortDefaultSha256 = "962e6c8f1ce4bcb447e6641317937a4e033ecef1ae91c94679ec9725888eb238";

/** The pinned Wine sortdefault.nls, not Wine's smaller ordinal l_intl.nls.
 * The four DWORD offsets are defined by Wine's load_sortdefault_nls.
 * LCMapStringW with plain LCMAP_UPPERCASE selects the first casing table. */
export function extractUser32UpperCase(source) {
  if (createHash("sha256").update(source).digest("hex")!==wineSortDefaultSha256)
    throw Error("Pinned Wine sortdefault.nls has changed; review USER32 casing data before updating the pin");
  const caseOffset=source.readUInt32LE(4), ctypeOffset=source.readUInt32LE(8);
  const words=source.readUInt16LE(caseOffset+2);
  if (caseOffset<16 || caseOffset%2 || ctypeOffset>source.length || caseOffset+4+words*2>ctypeOffset ||
      words<0x500 || source.readUInt16LE(caseOffset)!==1)
    throw Error("Invalid Wine sortdefault.nls casing section");
  const result=Array.from({length:words},(_,i)=>source.readUInt16LE(caseOffset+4+i*2));
  if (result[0]<0x500) throw Error("Wine default upper table unexpectedly lacks high planes");
  const checkSpan=(base,width)=>{
    if (!Number.isInteger(base) || base+width>result.length)
      throw Error("Invalid Wine case table index");
  };
  for (let i=0;i<256;i++) {
    checkSpan(result[i],16);
    for (let j=0;j<16;j++) checkSpan(result[result[i]+j],16);
  }
  for (let i=0;i<1024;i++) {
    checkSpan(result[256+i],32);
    for (let j=0;j<32;j++) checkSpan(result[result[256+i]+j],64);
  }
  return result;
}

export function buildUser32Case(wine,work,extractFunction) {
  const table=extractUser32UpperCase(readFileSync(join(wine,"nls/sortdefault.nls")));
  const source=join(wine,"dlls/kernelbase/locale.c"), wrappers=join(wine,"dlls/kernelbase/string.c");
  writeFileSync(join(work,"wine-user32-case-data.inc"),
    "/* Pinned Wine nls/sortdefault.nls default upper table; Wine-LGPL notice in dist/licenses. */\n"+
    "static const USHORT wine_default_upper[] = {"+table.join(",")+"};\n");
  writeFileSync(join(work,"wine-user32-case-functions.inc"),
    ["casemap","casemap_high","table_has_high_planes","put_utf16","casemap_string"]
      .map(name=>extractFunction(source,name)).join("\n\n")+"\n");
  writeFileSync(join(work,"wine-user32-case-wrappers.inc"),
    ["CharUpperBuffW","CharUpperW"].map(name=>extractFunction(wrappers,name)).join("\n\n")+"\n");
}
