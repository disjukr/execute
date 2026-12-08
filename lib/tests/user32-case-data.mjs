// Verify extraction against the unaltered pinned Wine sortdefault.nls tables.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {extractUser32UpperCase} from "../wine/dlls/user32-case-build.js";

const raw=readFileSync(new URL("../../vendor/wine/nls/sortdefault.nls",import.meta.url));
const upper=extractUser32UpperCase(raw);
const offset=raw.readUInt32LE(4)+4;
assert.equal(upper.length,raw.readUInt16LE(offset-2));
assert.ok(upper[0]>=0x500);
assert.deepEqual(upper,Array.from({length:upper.length},(_,i)=>raw.readUInt16LE(offset+i*2)));

function map(code) {
  const u16=index=>raw.readUInt16LE(offset+2*index);
  if (code<0x10000) return (code+u16(u16(u16(code>>8)+((code>>4)&15))+(code&15)))&0xffff;
  const supplementary=code-0x10000;
  const high=supplementary>>10, low=supplementary&1023;
  const address=u16(u16(256+high)+((low>>5)&31))+2*(low&31);
  return (code+(u16(address)|(u16(address+1)<<16)))>>>0;
}
for (const [lower,expected] of [[0x0061,0x0041],[0x00e9,0x00c9],[0x03c3,0x03a3],
    [0x03c2,0x03c2],[0x00df,0x00df],[0x10428,0x10400],[0x1e922,0x1e900],[0xd801,0xd801]]) {
  assert.equal(map(lower),expected,`Unexpected pinned Wine default mapping for ${lower.toString(16)}`);
}
const modified=Buffer.from(raw);
modified[offset]^=1;
assert.throws(()=>extractUser32UpperCase(modified),/sortdefault.nls has changed/);
console.log("Wine USER32 extracts and validates its pinned default casing table, including supplementary planes");
