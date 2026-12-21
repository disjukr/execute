# Standalone x64 JIT comparison

This benchmark feeds identical x86-64 bytes to Execute's patched kwemu and
[v64's page compiler](https://github.com/speedyHKjournalist/v64/blob/0937c5bde65f49e890de740040a76f2d5d80faea/src/rust/x64/pagegen.rs).
It builds two separate Wasm modules for Node. It changes neither the Execute
runtime nor the input checkouts.

## Run from the repository root

In addition to Node with Memory64, Zig, Binaryen, WABT, Git and tar,
this standalone benchmark needs Rust with `wasm32-unknown-unknown`.
Its toolchain is pinned in this directory. Supply a local
[v64 checkout](https://github.com/speedyHKjournalist/v64) containing commit
`0937c5bde65f49e890de740040a76f2d5d80faea`. The build uses a Git archive
of this revision and the same pinned unkernel sources and patches as Execute.

```sh
git submodule update --init vendor/unkernel
node dev/x64-jit/build.mjs ../v64
node dev/x64-jit/bench.mjs --smoke
node dev/x64-jit/bench.mjs
node dev/x64-jit/bench.mjs --reverse
node dev/x64-jit/bench.mjs --loops
node dev/x64-jit/bench.mjs --loops --reverse
```

On a hybrid CPU, use the same logical processor for each measurement.
`--reverse` reverses the case order and swaps the starting engine. The
runner saves raw samples, module hashes, build revisions, instruction counts
and code sizes in `build/x64-jit`. Each run overwrites the corresponding
results file. `--smoke` runs only the correctness checks.

## What is measured

- Each kernel ends at a guest page boundary. One call executes 4,096 copies
  of its body, with no system calls, file I/O, graphics or guest OS. The
  data kernels access a hot 4 KiB page. Reference values, the final IP and
  counter, vector lanes and written words are checked outside timed batches.
- kwemu uses shared Memory64, real page tables, the normal dispatch loop and
  Execute's 32,768-instruction heat threshold. The harness installs published
  functions synchronously between calls. A separate instrumented pass checks
  for JIT entry and interpreter handbacks.
- v64 uses its single-core Wasm32 layout, a primed data-page access cache
  and a direct call to a hot Long64 page with inline memory lookups. Every
  instruction must have a template. The runner rejects interpreter calls,
  unexpected helpers, early exits and instruction count mismatches. It skips
  v64's guest OS, heat detection, page lookup and cross-page chaining.
- Each engine warms up before 12 paired samples in alternating order. Both
  run the same number of calls per sample. Reported times include register
  reset and dispatch, in nanoseconds per body. Speedup is the median of the
  paired kwemu/v64 ratios. MAD is the median absolute deviation of those ratios.
- `--loops` repeats the register-only math 1, 4 or 8 times before each
  branch while keeping total arithmetic constant. It also compares `DEC ECX`
  with `SUB ECX, 1`. Only the first preserves the incoming carry flag.
- For first use, run e.g. `node dev/x64-jit/bench.mjs --first=integer`
  in a fresh process per sample. `firstMs` measures work from prepared
  core state to the first correct result. kwemu starts in the interpreter.
  v64 is asked to compile immediately. `readyMs` counts time through the
  last JIT installation, including kwemu's warm-up calls. `wasmMs` covers
  just synchronous Wasm compilation and installation. Lazy V8 compilation
  can move time into the first call. These timings do not predict app startup.

The results characterize specific loops. They do not estimate x86-32 game
frame rates or the cost of porting either JIT to a different CPU or memory ABI.
