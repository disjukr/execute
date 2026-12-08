// Standalone fixture policy; never imported by Execute's regular build.
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {stageCompilerBytes,stageDigest} from "./stage-contract.js";

export const stageMemoryPages=0x200;
const bytesPerPage=64*1024;

export function stageBuildEnv(base) {
  const env={...base};
  // Cargo uses its encoded flag variable ahead of RUSTFLAGS and all
  // target/config flag entries. Set precisely one fixture-owned flag set;
  // do not append or inherit caller-supplied ones in this build.
  delete env.RUSTFLAGS;
  env.CARGO_ENCODED_RUSTFLAGS=["-C","link-arg=--max-memory="+(stageMemoryPages*bytesPerPage)].join("\x1f");
  return env;
}

export function assertStageMemory(bytes) {
  // Validate the module before reading its single defined, private wasm32
  // memory limits. No Wasm runs and no ambient engine cap is inferred.
  assert(WebAssembly.validate(bytes),"Invalid stage compiler Wasm");
  let cursor=8;
  function u32(end) {
    let value=0;
    for(let i=0;i<5;i++) {
      assert(cursor<end,"Truncated stage compiler Wasm");
      const b=bytes[cursor++];
      assert(i!==4 || !(b&0xf0),"Invalid stage compiler wasm32 integer");
      value+=(b&0x7f)*2**(7*i);
      if (!(b&0x80)) return value;
    }
    throw Error("Invalid stage compiler Wasm integer");
  }
  while (cursor<bytes.length) {
    const id=bytes[cursor++];
    const size=u32(bytes.length), end=cursor+size;
    assert(end<=bytes.length,"Truncated stage compiler Wasm section");
    if (id===2) assert.equal(u32(end),0,"Stage compiler must not import host resources");
    if (id===5) {
      assert.equal(u32(end),1,"Stage compiler must define one private memory");
      assert.equal(u32(end),1,"Stage compiler memory must be unshared wasm32 with an explicit ceiling");
      const initial=u32(end), maximum=u32(end);
      assert.equal(cursor,end,"Unexpected stage compiler memory metadata");
      assert.equal(maximum,stageMemoryPages,"Stage compiler Wasm memory maximum must be exactly 512 pages (32 MiB)");
      assert(initial<=maximum,"Invalid initial stage compiler Wasm memory size");
      return maximum;
    }
    cursor=end;
  }
  throw Error("Stage compiler has no defined memory");
}

export function verifyStageArtifact(bytes) {
  assertStageMemory(bytes);
  const sha256=createHash("sha256").update(bytes).digest("hex");
  assert.equal(sha256,stageDigest,"Unexpected stage compiler SHA-256; see fixture README for the pinned inputs and canonical source/cache paths");
  assert.equal(bytes.length,stageCompilerBytes,"Unexpected stage compiler size");
  return sha256;
}
