// Explicit standalone experiment; normal Execute build never invokes this file.
import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {createHash} from "node:crypto";
import {copyFileSync,mkdirSync,mkdtempSync,readFileSync,realpathSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {dirname,join,relative,resolve,sep} from "node:path";
import {assertStageMemory,stageBuildEnv,verifyStageArtifact} from "./stage-artifact.mjs";

const [sourcePath,outputPath,mode]=process.argv.slice(2);
const local=mode==="--local-stages";
assert(!mode || local || mode==="--stages", "Unknown Iridia artifact mode");
const stages=local || mode==="--stages";
assert(sourcePath && outputPath,"Usage: node build.mjs PINNED_IRIDIA_CHECKOUT OUTPUT.wasm [--stages]");
const here=import.meta.dirname, repo=resolve(here,"../../../..");
const source=realpathSync(sourcePath), output=resolve(outputPath);
const git=(...args)=>execFileSync("git",["-C",source,...args],{encoding:"utf8"}).trim();
assert.equal(git("rev-parse","HEAD"),"d4a25e28c36092a8c4a665ae656584399d30fee2");
assert.equal(git("status","--porcelain","--untracked-files=no"),"","Iridia source files must match the pin");
assert(relative(repo,output).startsWith(".."+sep),"Build the experiment outside the Execute checkout");
const work=mkdtempSync(join(tmpdir(),"execute-iridia-compiler-"));
try {
  mkdirSync(join(work,"src"));
  copyFileSync(join(here,"compiler.rs"),join(work,"src/lib.rs"));
  if (stages) copyFileSync(join(here,"compiler-stage.rs"),join(work,"src/compiler-stage.rs"));
  copyFileSync(join(here,"compiler.Cargo.lock"),join(work,"Cargo.lock"));
  const dependencies=["iridia-dxbc","iridia-ir","iridia-passes","iridia-wgsl"]
    .map(name=>name+" = { path = "+JSON.stringify(join(source,name))+" }").join("\n");
  writeFileSync(join(work,"Cargo.toml"),`[package]
name = "execute-iridia-probe"
version = "0.0.0"
edition = "2024"
publish = false
[lib]
crate-type = ["cdylib"]
[features]
stages = []
[dependencies]
${dependencies}
serde_json = "=1.0.154"
[profile.release]
opt-level = "s"
debug = false
strip = "symbols"
lto = "thin"
`);
  const cargo=process.env.CARGO ?? "cargo";
  const env=stages ? stageBuildEnv(process.env) : process.env;
  if (local) {
    // Local SDK builds have platform-specific panic locations. Normalize
    // the build roots without changing the canonical fixture's digest.
    const roots=[source,process.env.CARGO_HOME || join(process.env.USERPROFILE || process.env.HOME,".cargo"),work];
    for (const [i,root] of roots.entries())
      env.CARGO_ENCODED_RUSTFLAGS+="\x1f--remap-path-prefix="+root+"=/execute/"+i;
  }
  execFileSync(cargo,["+1.99.0","build","--locked","--release","--target","wasm32-unknown-unknown",
    "--target-dir",join(work,"target"),...(stages ? ["--features","stages"] : []),...(process.env.EXECUTE_CARGO_OFFLINE==="1" ? ["--offline"] : [])],
    {cwd:work,stdio:"inherit",env});
  const artifact=join(work,"target/wasm32-unknown-unknown/release/execute_iridia_probe.wasm");
  const bytes=readFileSync(artifact);
  if (local) assertStageMemory(bytes);
  const digest=stages && !local ? verifyStageArtifact(bytes) : createHash("sha256").update(bytes).digest("hex");
  mkdirSync(dirname(output),{recursive:true});
  assert(relative(repo,realpathSync(dirname(output))).startsWith(".."+sep),
    "Compiler artifact parent must not resolve into the Execute checkout");
  writeFileSync(output,bytes,{flag:"wx"}); // Publish exactly the bytes that were verified.
  console.log(`Local Wasm ${bytes.length} bytes; SHA-256 ${digest}`);
} finally { rmSync(work,{recursive:true,force:true}); }
