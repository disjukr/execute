// SPDX-License-Identifier: MIT
// Optional, trusted local build cache. A change in a file's unrelated
// pages or its preferred image base should not invalidate every body.
import { createHash } from "node:crypto";
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";

export function createPulmuBuildCache(dir, compiler, passes, binaryen) {
  mkdirSync(dir,{recursive:true});
  const seed=createHash("sha256").update("pulmu-aot-v1").update(compiler)
    .update(readFileSync(new URL("../../pulmu/runtime/compiler.mjs",import.meta.url)))
    .update(readFileSync(new URL("../pulmu/postprocess.js",import.meta.url)))
    .update(readFileSync(new URL("./pulmu-aot.js",import.meta.url)))
    .update(JSON.stringify([passes,binaryen]));
  const checksum=(key,body)=>createHash("sha256").update(key).update(body).digest();
  return {
    key(bytes,abi,offsets,hints,weights) {
      const inputs=[abi,offsets,[...hints]];
      if (weights) inputs.push(Array.from(weights,String));
      return seed.copy().update(JSON.stringify(inputs)).update(bytes).digest("hex");
    },
    read(key) {
      try {
        const file=readFileSync(join(dir,key+".wasm.bin")), wasm=file.subarray(32);
        if (!checksum(key,wasm).equals(file.subarray(0,32))) return;
        const tables=WebAssembly.Module.customSections(new WebAssembly.Module(wasm),"pulmu.starts");
        if (tables.length!==1 || !tables[0].byteLength || tables[0].byteLength%2) return;
        const view=new DataView(tables[0]), starts=[];
        for (let i=0;i<view.byteLength;i+=2) {
          const offset=view.getUint16(i,true);
          if (offset>=4096 || offset<=(starts.at(-1)??-1)) return;
          starts.push(offset);
        }
        return {wasm,starts};
      } catch {
        // A missing or interrupted write is a normal build miss.
      }
    },
    write(key,wasm) {
      writeFileSync(join(dir,key+".wasm.bin"),Buffer.concat([checksum(key,wasm),wasm]));
    },
  };
}
