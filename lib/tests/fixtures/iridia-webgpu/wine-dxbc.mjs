import assert from "node:assert/strict";
import {createHash} from "node:crypto";

export function pinnedWineDxbc(wine) {
  assert.equal(createHash("sha256").update(wine).digest("hex"),
    "0464fefd5e8b4de7597f6b2cf291d6fba5f96947dad4b2aa21d8323686dbd1d7","Fixture provenance must match pinned Wine 11.23");
  return function dxbc(functionName,arrayName) {
    const start=wine.indexOf("static void "+functionName+"(");
    assert(start>=0,functionName+" missing in the pinned source");
    const end=wine.indexOf("\nstatic ",start+12);
    const block=wine.slice(start,end).replace(/#if 0[\s\S]*?#endif/g,"");
    const match=block.match(new RegExp("static const DWORD "+arrayName+"\\[\\]\\s*=\\s*\\{([^}]+)\\}"));
    assert(match,arrayName+" missing in "+functionName);
    const words=Array.from(match[1].matchAll(/0x[0-9a-f]{8}/gi),m=>Number.parseInt(m[0],16));
    const out=Buffer.alloc(words.length*4);
    words.forEach((word,i)=>out.writeUInt32LE(word,i*4));
    assert.equal(out.subarray(0,4).toString(),"DXBC");
    assert.equal(out.readUInt32LE(24),out.length,"malformed embedded container");
    return out;
  }
}
