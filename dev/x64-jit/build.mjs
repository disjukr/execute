// Standalone development benchmark. Neither engine is added to the npm package.
import { appendFileSync, copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { materializeKwemu } from "../../lib/kwemu/materialize.js";
import { buildWorkerModule } from "../../lib/process/process-memory.js";
import { outputOf, readText, runCommand } from "../../lib/build-tools.js";

const pin = "0937c5bde65f49e890de740040a76f2d5d80faea";
const here = import.meta.dirname;
const root = resolve(here, "../..");
const zig = process.env.ZIG ?? "zig";
if (!process.argv[2]) throw Error("Usage: node dev/x64-jit/build.mjs <v64 checkout>");
const repo = resolve(process.argv[2]);
const out = join(root, "build/x64-jit");
mkdirSync(out, { recursive: true });
const work = mkdtempSync(join(out, "inputs-"));
const run = (...args) => runCommand(args, work);
const version = (...args) => outputOf(args, root).trim();

try {
  const v64 = join(work, "v64");
  mkdirSync(v64);
  runCommand([
    "git", "archive", "--format=tar", "-o", join(work, "v64.tar"), pin,
    "src/rust", "gen", "lib/softfloat", "lib/zstd", "LICENSE", "LICENSE.MIT",
  ], repo);
  runCommand(["tar", "-xf", "../v64.tar"], v64);
  copyFileSync(join(here, "rust-toolchain.toml"), join(v64, "rust-toolchain.toml"));
  appendFileSync(join(v64, "src/rust/lib.rs"), "\n" + readText(join(here, "v64.rs")));
  runCommand([process.execPath, "gen/generate_interpreter.js", "--all"], v64);
  const cc = [zig, "cc", "-target", "wasm32-freestanding", "-c", "-O3", "-nostdlib",
    "-fvisibility=hidden", "-ffunction-sections", "-fdata-sections"];
  runCommand([...cc, "-DSOFTFLOAT_FAST_INT64", "-DINLINE_LEVEL=5", "-DSOFTFLOAT_FAST_DIV32TO16",
    "-DSOFTFLOAT_FAST_DIV64TO32", "-o", "softfloat.o", "lib/softfloat/softfloat.c"], v64);
  runCommand([...cc, "-DNDEBUG", "-DZSTDLIB_VISIBILITY=", "-I", "lib/zstd/wasm",
    "-o", "zstddeclib.o", "lib/zstd/snapshot.c"], v64);
  runCommand([
    "rustc", "--edition=2021", "--crate-type=cdylib", "--target", "wasm32-unknown-unknown",
    "-C", "target-feature=+simd128,+bulk-memory,+multivalue", "-C", "opt-level=3",
    "-C", "panic=abort", "-C", "overflow-checks=off", "-C", "codegen-units=1",
    "-C", "link-arg=--global-base=4096", "-C", "link-arg=--no-stack-first",
    "-C", "link-arg=softfloat.o", "-C", "link-arg=zstddeclib.o", "-C", "strip=symbols",
    "src/rust/lib.rs", "-o", "../v64.wasm",
  ], v64);

  const kw = materializeKwemu(root, work);
  runCommand([zig, "build", "--prefix", join(work, "zig-out")], kw);
  run(zig, "cc", "-target", "wasm64-freestanding", "-matomics", "-mbulk-memory", "-O2",
    "-fno-builtin", "-nostdlib", "-I", join(kw, "include"), "-DKW_SHARED_X64_DECODE=1",
    join(here, "kwemu.c"), "zig-out/lib/libkwemu-shared-x64.a",
    "-Wl,--no-entry,--export-memory,--export=setSharedJitThreshold,--export-table,--strip-all",
    "-Wl,-z,stack-size=1048576", "-o", "core.wasm");
  run("wat2wasm", join(root, "lib/process/thread.wat"), "-o", "thread.wasm");
  run("wasm-merge", "thread.wasm", "thread", "core.wasm", "core", "--all-features", "-o", "merged.wasm");
  run("wasm-opt", "merged.wasm", "--all-features", "-O2", "-o", "process.wasm");
  buildWorkerModule(work, join(work, "kwemu.wasm"));
  run("wat2wasm", join(here, "trace.wat"), "-o", "trace.wasm");
  run(zig, "cc", "-target", "x86_64-freestanding", "-c", join(here, "kernels.S"), "-o", "kernels.o");
  run(zig, "objcopy", "-O", "binary", "--only-section", ".text", "kernels.o", "kernels.bin");

  for (const name of ["v64.wasm", "kwemu.wasm", "trace.wasm", "kernels.bin"]) {
    copyFileSync(join(work, name), join(out, name));
  }
  const versions = {
    execute: version("git", "rev-parse", "HEAD"),
    unkernel: version("git", "-C", "vendor/unkernel", "rev-parse", "HEAD"),
    v64: pin,
    zig: version(zig, "version"),
    rust: outputOf(["rustc", "--version"], v64).trim(),
    binaryen: version("wasm-opt", "--version"),
    wabt: version("wat2wasm", "--version"),
  };
  writeFileSync(join(out, "build.json"), JSON.stringify(versions, null, 2) + "\n");
  console.log("Benchmark built in", out);
} finally {
  rmSync(work, { recursive: true, force: true });
}
