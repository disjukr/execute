import assert from "node:assert/strict";
import {test} from "node:test";
import {assertStageMemory,stageBuildEnv,verifyStageArtifact} from "./stage-artifact.mjs";

const wasmHeader=[0,97,115,109,1,0,0,0];
const section=(id,bytes)=>[id,bytes.length,...bytes];
const moduleWith=(...sections)=>new Uint8Array([...wasmHeader,...sections.flat()]);
const capped=moduleWith(section(5,[1,1,1,0x80,0x04])); // wasm32, min 1, max 512

test("the stage Cargo child environment replaces poison without mutating the parent",()=>{
  const settings={CARGO_HOME:"isolated registry",RUSTUP_HOME:"fixture toolchain",
    RUSTFLAGS:"-C link-arg=--max-memory=67108864",
    CARGO_ENCODED_RUSTFLAGS:"-C\x1flink-arg=--max-memory=67108864",
    CARGO_TARGET_WASM32_UNKNOWN_UNKNOWN_RUSTFLAGS:"-C link-arg=--max-memory=16777216"};
  const child=stageBuildEnv(settings);
  assert(!Object.hasOwn(child,"RUSTFLAGS"));
  assert.equal(child.CARGO_ENCODED_RUSTFLAGS,"-C\x1flink-arg=--max-memory=33554432");
  assert.equal(child.CARGO_HOME,settings.CARGO_HOME);
  assert.equal(child.RUSTUP_HOME,settings.RUSTUP_HOME);
  assert.equal(settings.CARGO_ENCODED_RUSTFLAGS,"-C\x1flink-arg=--max-memory=67108864");
  assert.equal(settings.RUSTFLAGS,"-C link-arg=--max-memory=67108864");
});

test("only a declared 0x200-page private Wasm memory maximum is accepted",()=>{
  assert.equal(assertStageMemory(capped),0x200);
  const alternatives=[
    [moduleWith(section(5,[1,0,1])),/explicit ceiling/], // unbounded
    [moduleWith(section(5,[1,1,1,0x80,0x08])),/exactly 512 pages/], // 1024
    [moduleWith(section(5,[1,1,1,0xff,0x03])),/exactly 512 pages/], // 511
    [moduleWith(section(5,[1,3,1,0x80,0x04])),/unshared/],
    [moduleWith(section(2,[1,1,97,1,98,2,1,1,0x80,0x04])),/must not import/],
    [moduleWith(),/no defined memory/],
    [capped.slice(0,-1),/Invalid stage compiler Wasm/],
  ];
  for (const [input,error] of alternatives) assert.throws(()=>assertStageMemory(input),error);
  assert.throws(()=>verifyStageArtifact(capped),/Unexpected stage compiler SHA-256/);
});
