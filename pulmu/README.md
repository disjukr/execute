# Pulmu

Pulmu is Execute's x86-to-WebAssembly engine for i386 and AMD64. It is
written in MoonBit and has its own [MIT license](LICENSE). Every tier
uses the same [Memory64 frame](runtime/frame) and [dispatcher](runtime/dispatch).
A thread keeps its registers, flags, instruction budget and mappings as
it moves between tiers.

| Execution tier | When code is produced | What runs |
| --- | --- | --- |
| [Tier 0](tier0/README.md) | At build time | Generated instruction handlers consume decoded operands. |
| [Tier 1](tier1/README.md) | During execution | A baseline JIT translates frequently visited blocks and regions. |
| [Tier 2](tier2/README.md) | On promotion | An optimizing JIT specializes hot paths using Tier 1 observations. |
| [Tier 3](tier3/README.md) | Offline | Verified pages from an image pack run when the mapped code matches. |

The [x86 definitions](x86), [lifter](compiler/ir), [control flow](compiler/cfg),
[optimizations](compiler/optimize) and [Wasm backend](compiler/backend/wasm)
share instruction semantics. The [runtime](runtime/js) binds the CPU to
[memory](runtime/memory), [profiles](runtime/profile) and compiler workers.
The [reference interpreter](reference/interpreter) and its [test bridge](reference/bridge)
run separately for differential checks. The [benchmarks](bench) exercise
the compiler and generated code.

See the [roadmap](ROADMAP.md), [implementation and test coverage](VERIFICATION.md)
and [benchmark results](PROGRESS.md) for all four tiers. The
[stability checks](STABILITY.md) distinguish failures, Windows build exclusions
and hardware rounding differences. The [PE32 measurements](PE32.md) cover
paired replays, i386 programs, hardware checks and browser runs. These
documents are in Korean.

Use MoonBit 1.0.0-rc2 (tested with `ca74ebe6d`) from this directory.

```sh
moon check --deny-warn
moon test --target wasm
moon test --target wasm-gc
moon test --target native
```

## Check the x87 results independently

From the repository root, run `node --test lib/tests/pulmu-x87.mjs`.
The test runs the reference interpreter and Tiers 0 through 3 in i386
and AMD64 mode. It checks raw 80-bit stack contents, including empty
slots, physical tags, control and status, memory and comparison flags.
The expected digests come from a separate x86-64 processor. The normal
run uses the saved digests without a native helper or game files.

To inspect an individual mismatching input on x86-64, build the optional
[hardware oracle](../lib/tests/fixtures/x87-native.c) and point
`PULMU_X87_ORACLE` at it. For example, in PowerShell with Zig on PATH,

```powershell
zig cc -O2 -mno-red-zone lib/tests/fixtures/x87-native.c -o build/x87-native.exe
$env:PULMU_X87_ORACLE = (Resolve-Path build/x87-native.exe).Path
node --test lib/tests/pulmu-x87.mjs
```

Each record selects a fixed instruction in the helper. It restores the
input with FRSTOR and reads back the result with non-waiting FNSAVE.
Guest pointers and opcodes are checked against the guest instruction
and operand, independently of the host's pointer reporting. For the
five irrational load constants followed by FSTP, the saved hardware
state of each load becomes the input to the store. The test compares
both store widths, all eight stack positions and all four rounding
modes at each supported precision.

The split store regressions also exercise a read-only suffix at every
page split for 14 x87 stores. Pulmu checks a pending exception before the
operand. A new exception that suppresses the store leaves the destination
untouched. A precision exception alone still requires write permission.

On Windows x64, this optional [store fault probe](../lib/tests/fixtures/x87-store-faults-native.c)
compares a normal store with a fault and retry on two pages it allocates.
It runs the test thread on each logical CPU in the process affinity mask.
Each row reports write faults and the number of times the writable prefix
had changed at the fault. Counts can differ between cores. The probe fails
if the final bytes or x87 status differ from the ordinary store.

```powershell
zig cc -O2 -mno-red-zone lib/tests/fixtures/x87-store-faults-native.c -o build/x87-store-faults-native.exe
.\build\x87-store-faults-native.exe
```

## Check SSE against a separate CPU

Run `node --test lib/tests/pulmu-sse.mjs` from the repository root.
The test covers packed single and double addition, subtraction,
multiplication, division and square root, COMI and UCOMI at both
precisions, and scalar and packed conversions from double to single
precision. It checks destination lanes, the unchanged source, MXCSR,
the six comparison flags and instruction completion in i386
and AMD64 mode. The digest includes each input and its expected output.
Cases cover all four rounding modes, both states of the precision flag,
denormals-are-zero, flush-to-zero and competing exceptions within a lane.

For a record-by-record comparison, compile the optional
[SSE helper](../lib/tests/fixtures/sse-native.c) on x86-64. It selects
one of sixteen fixed instructions, masks hardware traps and restores MXCSR
before writing each response. The normal test uses the saved digests.

```powershell
zig cc -O2 -mno-red-zone lib/tests/fixtures/sse-native.c -o build/sse-native.exe
$env:PULMU_SSE_ORACLE = (Resolve-Path build/sse-native.exe).Path
node --test lib/tests/pulmu-sse.mjs
```

## IA-32 decimal adjustments

Run `node --test lib/tests/pulmu-decimal.mjs` from the repository root.
The test compares all five execution paths with a saved digest of
6,400 hardware cases. It covers each AL input, incoming AF and CF
for DAA, DAS, AAA and AAS, and several AAM and AAD radices.
Only defined flags contribute to the digest. A separate regression
checks the fault PC and unchanged state for AAM with a zero divisor.

For a direct comparison on a Windows host that supports 32-bit x86
processes, build the [IA-32 helper](../lib/tests/fixtures/decimal-native.c).
It executes a fixed set of instructions selected by number.

```powershell
zig cc -target x86-windows-gnu -O2 lib/tests/fixtures/decimal-native.c -o build/decimal-native.exe
$env:PULMU_DECIMAL_ORACLE = (Resolve-Path build/decimal-native.exe).Path
node --test lib/tests/pulmu-decimal.mjs
```

## Run the Windows process tests

From the repository root, use the Execute build tools, MoonBit and
WABT's `wat2wasm` on PATH. Run `pnpm test:pulmu:process`. To keep a build
and run the tests separately, use the following commands.

```sh
node lib/build.js --with-tests build/pulmu-process
node lib/tests/pulmu-process.mjs build/pulmu-process
```

The process uses Execute's PE loader, virtual memory, services and Wine
libraries for both instruction sets.
[The engine build](runtime/dispatch/build.mjs) compiles the MoonBit
decoder and planner to linear Wasm, generates the Tier 0 handlers, and
assembles the dispatch, memory and instruction helpers. Binaryen links
the components with `wasm-merge` and optimizes the result with
`wasm-opt -O3`. The engine build sets Binaryen's combined inlining
limit to 8192 bytes to keep large handler bodies out of the Tier 0
loop. The limit applies when considering inlining, so the emitted
loop can be larger. The `execute.pulmu` section of `assets/process.wasm`
contains an import-free compiler. Its single `pulmu.execution` section
holds the complete execution module for both AMD64 and i386.
The server compiles that image once and sends it to the CPU workers.
Each instance binds its own Memory64, translation cache layout, epoch
word, ownership policy and trace setting. Compiler workers need no guest
memory. The process test reads only that build, checks the
CPU imports and runs PE files including the UCRT, heap, dispatch and
Media Foundation fixtures. The tests need no installed Windows DLLs or
proof tools. Unsupported instructions report the guest module, offset
and instruction bytes.

Run `pnpm test:pulmu:browser` against the same build to exercise real
browser workers with a private Chrome profile on loopback. The suite
checks x64 and x86 Windows controls, multi-threaded execution,
synchronization, branches and UCRT math. In both guest modes two readers
load a word across a page boundary while a third thread repeatedly changes
the second page between read-only and writable. Each reader acknowledges
every new value before the writer can publish the next one.
The process memory tests also queue a protection change on another
worker while the CPU is running a split instruction. The next slice
must see the replacement bytes or the new execute fault in every tier.
Set `EXECUTE_TEST_CHROME` if the browser is outside the usual location.
The process tests also run i386 programs through the shipped WoW64 host.
Run `node lib/tests/check.mjs build/pulmu-process` for the full common
process regression suite against the same artifacts.

## Launch a local Windows app

Use the [development launchers](../dev/README.md#pulmu-cpu-and-benchmarks)
from the repository root. Pass `--runtime` to reuse an existing Windows
build. Use `--no-tier2` to keep baseline compilation and bundled DLL
pages while disabling automatic promotion.

```sh
pnpm dev:godot --manager
pnpm dev:godot --runtime build/pulmu-process --play --measure 10
pnpm dev:helltaker --first-frame
pnpm dev:helltaker --live-cpu --first-frame
pnpm dev:helltaker --runtime build/pulmu-process --measure 10 --out build/helltaker-run
pnpm dev:chrome
pnpm dev:apps
pnpm dev:blender --vulkan
```

Use [`--live-cpu`](../dev/README.md#helltaker-on-direct3d-11) with Helltaker
or Godot during MoonBit development. It serves a fresh CPU from memory,
reuses the Windows runtime and skips DLL packs from a different compiler.
Use the full build to verify offline compilation before release.

The applications are supplied locally. `pnpm dev:godot --help` describes
the executable and project paths. Measuring gameplay imports the project
in an isolated guest and samples WebGPU frames after startup.
[Helltaker](../dev/README.md#helltaker-on-direct3d-11) can stop at the
first bitmap or check the first Enter response before sampling dialogue.

For an isolated Helltaker run use `--tier0` for the generated interpreter
or `--tier1` for the baseline JIT. Both skip offline DLL pages. Compare
`--tier1-mode worker`, `--tier1-mode module` and `--tier1-mode sync`
with the same build to separate translation and browser compilation.

### Compare execution tiers

Use the [tier benchmarks](../dev/README.md#tier-comparisons) to compare
different settings against the same PE bytes and Windows runtime.

```sh
node dev/bench-tier1.mjs --runtime build/pulmu-process --tier0 --peer --browser --detail --rounds 5 add-mem load-linked
node dev/bench-tier1.mjs --runtime build/pulmu-process --async --detail --rounds 5 --all
node dev/bench-tier1.mjs --runtime build/pulmu-process --tiers --peer --browser --detail --rounds 5 hot cycle field-read record-loop
node dev/bench-tier1.mjs --runtime build/pulmu-process --promote --peer --detail --rounds 5 --out build/promote.json hot cycle field-read record-loop
```

`--tier0` compares the generated interpreter with synchronous Tier 1.
`--async` compares synchronous and worker compilation at Tier 1.
`--tiers` forces each synchronous compiler on the same PE with a fixed
48-visit threshold. Each tier still discovers its own regions. Persistent
guard failures and page splits can trigger a local Tier 1 repair.
`repairRetired` counts instructions in those replacement bodies.
`--promote` compares two asynchronous launches of the same Pulmu build
in Chrome. Only the second can promote hot entries to Tier 2. Both use
an empty page registry on launch, without DLL packs or a disk profile.
Check `tier2Retired` in the separate detail run before attributing a
difference to promotion. Short programs may finish before installation.
The JSON ratio is the second execution time divided by the first.

The field tests put arithmetic between neighboring loads or stores.
The record and scaled loops split the store and reload across blocks.
Use `--peer` to exercise shared memory with a suspended second thread.

The benchmark alternates configurations and checks the checksum and
retired instruction count. `--detail` measures worker activity and tier
usage in a separate run. Application times also include input, worker
scheduling and graphics.

### Paired Helltaker measurements

Use a local game installation. Compare asynchronous Tier 1 and automatic
promotion on the same build. A separate pair can measure the effect of
adding packs to the optimizing configuration.

```sh
node dev/bench-helltaker.mjs --engine base=worker=build/pulmu-process --engine opt=promote=build/pulmu-process --rounds 8 --out build/puzzle-promotion
node dev/bench-helltaker.mjs --engine opt=promote=build/pulmu-process --engine packed=full=build/pulmu-process --rounds 8 --out build/puzzle-packs
```

Each engine gets a new Chrome profile in each round. Launches within a
round for that engine reuse the profile. The driver rotates the order,
verifies two moves and writes paired ratios against the first engine to
`summary.json`. Each launch number has its own table. Use `--resume` to
finish or extend a matching experiment. Keep `--trace-pulmu` in a separate
experiment because tracing changes the dispatch path.

Available modes include `tier0`, `sync`, `module`, `worker`,
`loop` (experimental promotion of sampled PE32 call loops only),
`paths` (experimental private paths on i386 and AMD64),
`auto` (experimental per-path selection and feedback),
`promote` (normal automatic Tier 2), `aot` (packs with Tier 1)
and `full` (packs and automatic Tier 2). For replay comparisons, `profile`
and `profile-aot` keep automatic promotion and learned profiles enabled.
Both disable the persistent cache of compiled pages. Only `profile-aot`
enables packs after the first launch. Pass `--repeat 2` to compare the
second launches separately from the first. For `auto`, the second launch
can reuse [selection history](tier3/README.md) while the ordinary compiler
revalidates each new nomination. The four-arm startup comparison uses
fresh browser profiles and a different launch order in each round.

```sh
node dev/bench-helltaker.mjs --engine a=worker=build/pulmu-process \
  --engine b=promote=build/pulmu-process --engine c=paths=build/pulmu-process \
  --engine d=auto=build/pulmu-process --rounds 4 --out build/puzzle-selection
```

For compiler contention experiments, append a worker cap to a background
mode, for example `--engine one=worker@1=build/pulmu-process` and
`--engine two=worker@2=build/pulmu-process`. Guest CPU pressure and the
queue length can still reduce concurrency below that cap.

With `--trace-pulmu`, the CPU samples execution time at
irregular intervals inside the linked dispatcher. Run
`node dev/report-pulmu.mjs --timings --trace path/to/pulmu.json --limit 12`
to see worker totals, bodies by tier and image, and the time between
successive bodies. The report subtracts the average cost of a clock
read on that thread. An estimate multiplies the mean sampled interval
by the corresponding call count. Missing estimates have no samples.

For TrackMania in `dev/graphics-targets.mjs`, select
`--trace-pulmu-execution` to retain private translations while
sampling the same dispatcher. The browser option is
`pulmuTrace: "execution"` together with `onPulmu`. In this mode
snapshots mark each thread and interval with `traceMode: "execution"`.
Adapter move and probe counts are absent. For those counts use
`--trace-pulmu`, which routes moves through the shared adapter.
Both profiles add accounting overhead. Measure wall time separately
with tracing disabled.

The Tier 0 timing covers warm re-entry. Host calls, scheduling gaps
between slices, page discovery, compilation and installation are outside
the sampled intervals. Transfers include dispatcher accounting in the
instrumented build. AOT totals include host shortcuts, which have their
own image rows. Compare the sample counts before drawing conclusions
about small differences. Worker times overlap and can include stalls.

The PE32 process runner can yield at a committed block boundary once
it has retired at least 64 instructions and has 64 or fewer left in
its quantum. For quanta of at least 2,048 instructions the remaining
allowance may be up to 192 instructions, enough for one full profiled
path. The scheduler charges exactly the work done. The next
slice starts at the saved PC. `budgetYields` counts these early returns
and `budgetUnused` sums the unused allowance. `shortBudget` includes
both yields and actual short-budget retries. Only `runQuantum` can
return early for this reason. `PagedCpu.run` still honors exact cuts.

The `retries` rows count exits to Tier 0 for a short remaining budget
(`budget`), a failed specialization (`guard`) or a cross-page operand
(`split`). One exit can retire several instructions or fault before the
first one commits. `retryMs` measures that replay. `eligible` counts
retries that made progress and reached a repairable entry at the same epoch.
A guard can reactivate a saved baseline (`restored`). `recompiled` and
`compileMs` cover new local translations. Use the raw thread counters
for totals since the report limits its output to the busiest rows.

The `addressGuards` rows count nonblocking translation probes by thread
and requested permission. A usable hit has a matching tag and rights
and returns a page-aligned host address. A later version check can
still fail. A miss can use the ordinary instruction path in the same
tier. These are separate from interpreter retries.

The `hostWaits` rows use wall time through the last detailed thread
snapshot. They count completed broker round trips by operation, OpenAL
requests and waits for mappings, suspension, futexes or network events.
They exclude local cache hits. Reacquiring a mapping after a request
can add a separate mapping wait. The time includes scheduling delays,
and waits on different threads can overlap. Avoid adding them to the
estimated CPU time. Traces retain counts, totals and maximum durations
without copying request arguments. For numeric broker requests the CLI
keeps the original operation and adds the service name from the current
Windows service header where available.

The `profileCoverage` rows count blocks produced by physical compiler
jobs. `regionBlocks` counts the subset compiled from multiple pages.
Within that subset, `regionAdvised` counts matching Tier 1 summaries,
`regionWeighted` counts matching execution profiles, and `regionPaths`
counts preferred branch targets. The percentage uses `regionBlocks` as
the denominator. These counters do not measure time spent in the code.
The same report counts blocks with a profile-driven memory group as
`profiledGroups`. The denominator for this percentage is all compiled
blocks at that tier. The `passes` rows separate complete read and write
groups (`profiledReadGroups`, `profiledWriteGroups`) from shorter
sections (`profiledSections`). `profiledChecksSaved` counts the checks
eliminated on one successful trip through each generated group.

In each thread's translation summary, `engineBytes` measures the capacity
of the execution modules' private linear memories. This includes the
decoder, prepared blocks, link tables and space the allocator can reuse.
It excludes shared guest RAM, JavaScript objects and browser-generated
machine code. A page sweep can lower `prepared` and `decoded` without
shrinking the underlying linear memory.

### Dispatch and register passing

```sh
node dev/bench-pulmu-links.mjs --runtime build/pulmu-process --verify
node dev/bench-pulmu-links.mjs --runtime build/pulmu-process --verify --jit
node dev/bench-pulmu-links.mjs --runtime build/pulmu-process --rounds 15 > build/links.json
node dev/bench-pulmu-links.mjs --runtime build/pulmu-process --rounds 15 --reverse > build/links-reverse.json
node dev/bench-pulmu-links.mjs --runtime build/pulmu-process --jit > build/links-jit.json
```

This V8 experiment needs `wat2wasm`. It runs the packaged dispatcher with
2 to 64 separate Wasm modules. Each implements one AMD64 `LOOP`. Every
other edge has a known successor. The control returns to the dispatcher
after each instruction. Four variants compare table lookup (`table`,
`table-tail`) and an imported successor (`direct`, `tail`) with ordinary
and tail calls. All four save the same state. An invalid table link
contains a null function reference until reinstallation. `carry`
skips the intermediate PC and stop reason stores. `live` also passes RCX
in the spare argument of the dedicated successor entry. All external
entries keep the common five-argument ABI.

`--verify` runs a separate untimed check with dispatch counters. It
asserts the exact number of calls from the dispatcher for each working
and invalid link. Runs without this flag disable the counters.

Each configuration checks short budgets, an invalid link, a stale epoch
and the final fallthrough before timing. The JSON includes individual
samples, median nanoseconds per instruction, median absolute deviation
and ratios paired with the dispatcher. `--reverse` reverses the order of
module counts. This isolates a favorable case for direct calls. It omits
the cost of discovering, installing and invalidating links in a game.

`--jit` runs the same instructions through the packaged Tier 1 compiler.
It compares one entry per module, a separate Wasm wrapper that calls a
pair of existing modules directly, one JIT body per pair, and one JIT
body for the whole loop. The wrapper checks the committed PC, budget,
stop reason, link validity and live epoch. The two merged layouts check
short budgets and final state within the same immutable code page.
JSON records the number of bodies and wrappers and the sum of their
Wasm byte lengths. Repeat with `--reverse` to check for order effects.

### Save and replay guest instructions

A local capture runs a short prefix in the generated Tier 0 interpreter,
on the guest's own CPU frame. It charges those instructions once and
continues with the remaining budget. Only the instrumented worker has
the recorder. The files under `--out DIR/segments` contain live program
code and memory. **Use a private output directory and keep it local.**
The temporary page receives the records through its dedicated worker.
The server only serves the original list of read-only assets.

From the repository root, supply a new output directory on each run.

```sh
pnpm dev:helltaker --runtime build/pulmu-process --tier1 --measure 3 --puzzle --record-pulmu --out build/unity-capture
pnpm replay:pulmu --runtime build/pulmu-process --rounds 0 build/unity-capture/segments
pnpm replay:pulmu --runtime build/pulmu-process --rounds 12 --out build/unity-cost.json build/unity-capture/segments/001.json
```

Add `--record-pulmu` to a [fixed A01 drive](../dev/README.md#fixed-a01-drive)
using `--tm-engine worker --tm-roundtrip --tm-fixed-step --out build/a01-capture`.
The recorder spaces regular samples on each worker by 500 million retired guest
instructions during course loading and by 100 million while driving.
Each stage starts a fresh counter. A sample waits for an eligible instruction
in the game executable. Immediate service responses are kept with their
requests. The optional `retiredBefore` field gives the worker's
position in that stage. Select course loading or driving separately.

```sh
pnpm replay:pulmu --runtime build/pulmu-process --stage loading build/a01-capture/segments
pnpm replay:pulmu --runtime build/pulmu-process --stage driving --rounds 12 --out build/driving-cost.json build/a01-capture/segments
```

For either game, add `--record-page RVA` to `--record-pulmu` to start
captures only on the 4 KiB page containing a measured image offset.
Use a decimal or hexadecimal RVA from the Unity player or the track
executable. You can supply up to 64 offsets. The filter applies to the
first instruction of a capture. A recorded service response can resume
elsewhere. Replay the result with `--hot-path --checkpoints` to check
a private promotion against the reference and the original Tier 1 code.

The [recorder](bench/record.mjs) stores the initial and final frame,
the ordered instruction addresses, observed permissions and the pages
accessed by the CPU. Aliases refer to a single backing page. The replay
provides its own lock storage. When execution resumes after an external
event, the next part supplies its recorded registers and visible memory
effects. The [replay](bench/replay.mjs) checks the previous part before
applying that input. It never calls Windows services or emulates the
schedule of other threads. When another worker changes memory between
instructions, replay checks the old bytes, applies the recorded write
and resumes at the same PC. A race within a single instruction can
still invalidate a sample. Keep mismatches as diagnostic failures.

The default `--memory checked` provides a page lookup service with no
process translation tags. Use `--memory shared` to restore the observed
cache permissions and two mapping readers, or `--memory exclusive` to
allow the dispatcher to claim the single reader. Both use the
[process layout](bench/replay-memory.mjs) for 64 translation entries and
256 stripes. In PE32, only the recorded low-page entries allow direct
access. A mapping certificate also covers the 14-byte instruction fetch
suffix. The validation pass counts calls to the page service separately
from actual page table walks. The [replay adapter](bench/replay-cache.wat)
uses WABT's `wat2wasm` to keep tag hits and fills inside Wasm during
timing. Misses still use the test page table. Independent runs cannot
predict lock contention.

```sh
pnpm replay:pulmu --runtime build/pulmu-process --memory shared --rounds 12 --out build/shared.json build/unity-capture/segments
pnpm replay:pulmu --runtime build/pulmu-process --memory exclusive --rounds 12 --out build/exclusive.json build/unity-capture/segments
```

The report counts adjacent memory loads and stores that use the same
register and width. A pointer load replaces its own base register with
a pointer-sized value. These counts help locate copy and traversal loops.
A single occurrence cannot identify the purpose of a routine.

The independent interpreter checks each PC. Every tier checks the full
slice and then the recorded branches, calls and returns. Use
`--transfers` with `--out` to include the ordered transfers. Tier 3
compiles the observed page entries before execution. Tier 1 and Tier 2
use their synchronous compilers so a short capture can enter each tier.
`--observed` sends the JIT through the short Tier 0 warmup and recorded
branch path (`follow: "observed"`, threshold 2). This exercises the
compiler's existing profile reader without worker scheduling noise.
Add `--checkpoints` to compare all 128 frame slots, retired counts and
every mapped page against the interpreter at intermediate stops. These
include short budgets, the 64-instruction poll boundary, a sample of
branch and call sites, and every recorded external write. The check
runs on separate untraced instances after two full passes. AOT gets
additional restart points only for this check. Use `--rounds 0` to
skip timing.

Use `--promote-after 1024` to add two worker runs on the same input.
Both use the page registry and the worker compiler with a two-visit
warmup. Only the second can request Tier 2. The compiler responds
synchronously. The fixed instruction threshold replaces the browser
cost model to make promotion reproducible on short captures. Use the
actual browser to measure worker contention and installation latency.

In JSON, `parts[].workers` reports the first pass and the cumulative
`afterFour` counters, including Tier 2 requests, installations, bytes
and retired instructions. A request alone does not establish that
optimized code ran. The optional checkpoint comparison includes both
worker runs. `workerTimings` alternates their order separately from
the four individual tiers. A nonzero `jobsDuringTiming` means that the
samples include additional compilation after warmup.

To compare a specific PE32 call loop, take the callee PC and its return
PC from an asynchronous Tier 1 trace. Use the same guest image and
addresses as the recording. For example, pass both PCs in hexadecimal
to the replay command.

```sh
node dev/replay-pulmu.mjs --runtime build/pulmu-process --memory exclusive \
  --loop-profile build/a01-worker/pulmu.json --call-loop "$callee,$return_pc" \
  --stage driving --checkpoints --out build/loop.json build/a01-capture/segments
```

This selects parts containing both entries and requires immutable code
windows. The profile supplies the public labels of the two Tier 1 bodies.
A cold call can name an entry on a page that this segment never used.
Replay keeps the label as a boundary and compiles only recorded bytes.
`parts[].regions` compares both bodies
with the same pair after replacing just the callee entry. It counts JIT
calls, Tier 2 instructions, and frame inputs and outputs weighted by calls.
`regionTimings` alternates the two prepared configurations after a
single-step pass through the recorded pages. Setup and that pass are
outside the timed samples. Use `--tm-engine worker` and `--tm-engine loop`
to include asynchronous compilation and installation in a real drive.
For either policy the fixed-step harness records `installedLoops` when the
build supports call loops. Each entry contains the public head in hex,
the Wasm size in bytes, and the page time in milliseconds when the notice
arrived. A missing promotion stays in the results with an empty array.
Use a separate trace to check how much code actually ran in that loop.

For a four-way comparison use the same build with `worker`, `promote`,
`paths` and `auto`, labeled A through D. Launch in the orders ABDC, BCAD,
CDBA and DACB with a new profile each time. Pass the 16 `tm.json` paths
in that order to `node dev/compare-trackmania.mjs --selection`. The first
comparison is the default `promote` versus `auto`. To check reuse separately,
add `--tm-reuse-choices` to a fixed-step `--tm-engine auto` round trip.
The driver verifies a training run and another launch on the same origin
with selection profiles and no cached modules or packs.

On a [recorded cycle](../dev/bench-pulmu-cycle.mjs), use `--auto-passes`
to hold the path fixed and let the worker select its transformations.
Add `--compare-runtime DIR --auto-baseline` to send the same request to
two compilers. Run `--count-auto --rounds 0 --warmup 0 --check-cuts`
separately to check completed fast iterations and precise recovery.
During a detailed game run, `functionCommits` counts completed fast
iterations even when the same body also handles precise execution.

To measure an earlier competing path, add `--early-body ID`. Choose
the earlier callee's Tier 1 `bodyId` on the same thread in the profile.
The `early` control uses those boundaries and fresh votes from a
separate Tier 1 pass. It replaces the return PC with the generic path
while retaining the same two baseline regions. Segments where the
generic selector cannot produce that path are skipped. Compare
`parts[].regions` and `parts[].loopWindow` to see how much each version
actually covers. The worker and live installation order are tested
separately.

Add `--loop-repeats 32` to measure the longest continuous run of complete
trips in each part, selected by instruction count. A trip has to visit
the return site and reach the callee again within 512 instructions.
An external write breaks the series. Each repetition restores the same
reference CPU and memory state, times just execution, then compares every
CPU slot and page. `parts[].loopWindow` gives the entry offset in retired
instructions, trips, instruction count, repeats and alternating timings.
It is null when the part has no complete run without an external write.

With `--checkpoints`, `parts[].loopBudgets` counts an additional check
of each prepared configuration. Replay selects the shortest and longest
complete trips of at most 512 instructions that visit the return PC.
For each distinct length it restores the same recorded entry for every
budget from one instruction through the full trip, applies external
writes at their original positions, and compares the frame and memory
to the reference CPU. The number is zero when a recording contains
only a partial trip or no eligible trip.

The report counts retirements in traced code. It counts page service
calls in untraced code during the first and fourth passes. The second
and third passes let cold entries finish warming up.
The timed instances run separately, without tracing. The report separates
setup, first execution and warm samples. Restore and checks are outside
the timed intervals. Compare the selected changes again in the games.

### Local application packs

Select hot executable pages from an application and its DLLs. Use the
same runtime that produced the trace. Tracing with automatic promotion
records completed Tier 1 blocks and branch outcomes in `blockCounts`.
Tier 1 alone leaves these counters disabled. From the repository root, run

```sh
node dev/bench-helltaker.mjs --engine learn=profile=build/pulmu-process --engine base=worker=build/pulmu-process --rounds 1 --trace-pulmu --out build/trace
node dev/pulmu-app.mjs --runtime build/pulmu-process --trace build/trace/round-1/engine-learn/pulmu.json --image build/graphics/helltaker/UnityPlayer.dll --image build/graphics/helltaker/MonoBleedingEdge/EmbedRuntime/mono-2.0-bdwgc.dll --out build/local-app --pages 64 --cache build/local-app-cache --only
node dev/bench-helltaker.mjs --engine history=profile=build/local-app --engine pack=profile-aot=build/local-app --repeat 2 --rounds 6 --out build/replay
```

The output is a new runtime directory. **Keep it and the cache private.**
The pack contains executable bytes from the files you supplied. No image
is added to a normal build. Supply multiple `--trace` or `--image` arguments
to merge training runs or libraries. Use `--only` to disable the built-in
pack routes as in this example. Omit it to append an application pack to
the DLL packs in your original runtime.

A block row contains its offset within the page, instruction count, visits
and taken branches. The last field is -1 for a block without a conditional branch.
At each offset the builder combines compatible observations and discards
conflicting sizes or branch kinds. It sends up to 128 frequently visited
blocks per page to the Tier 3 compiler. The totals `observed` and
`conditional` count supplied hints. A match requires a compatible decoded
block. Traces without these rows still select pages by entry activity.

The page budget applies across images. Each page can have up to `--roots`
observed offsets (default 64). Retired instructions and the cost of frequent
transfers determine priority. The first `--primary` pages (default 8) go in
the initial pack, with the rest loaded in chunks. Compare `--passes none`,
`default` and `compact` to measure the cost of additional Binaryen passes.
The cache key covers the compiler, settings, ABI, fetch bytes, offsets and
block weights.
Every body, including cache hits, is checked against the interpreter at a
different image base. The live loader verifies the whole fetch window after
relocations. A changed window falls back to dynamic translation.

`pulmu-application.json` reports training coverage, missing roots, verified
blocks, incremental reuse, build time and size. To check actual coverage,
run the replay benchmark separately with `--trace-pulmu` and change its
output to `--out build/replay-traced`. Read the second launch with
`node dev/report-pulmu.mjs --coverage --trace build/replay-traced/round-1/engine-pack/run-2/pulmu.json --runtime build/local-app`.
The report counts instructions attributed to actual pack bodies, excludes
host shortcuts and lists the hottest unserved entry RVAs. An entry can be
inlined into a dynamic module or skipped entirely on a different path.

## Differential tests

Run `pnpm test:pulmu:moonbit` from the repository root with the build
tools above and Zig on PATH. Set `PULMU_FULL=1` to continue through the
final return in every program and expand the decoder matrix.

The [test bridge](reference/bridge/cpu.mjs) runs an independent
MoonBit interpreter for per-instruction diagnostics. The
[recorded checkpoints](../lib/tests/pulmu-checkpoints.mjs) verify the
original reference states and the number of comparisons per test. These
cover PE programs, defined register and flag results, XMM lanes, memory
and intermediate service exits. The PE cases use a separate digest for
the final return under `PULMU_FULL=1`.

* [Engine tests](../lib/tests/pulmu-engine.mjs) exercise the generated
  CPU, including the common entry ABI, branch accounting, invalidation,
  leases, split operands and precise exits. They also invoke the bound
  handlers directly for instructions usually handled inline. Set
  `PULMU_FORM_SWEEP=1` to add a larger matrix of prefixes, ModR/M
  groups, x87 escapes, VEX forms and vector immediates in both modes.
* [Differential tests](../lib/tests/pulmu-differential.mjs) instantiate
  the production CPU without a compiler. They compare it to the
  [MoonBit reference adapter](reference/bridge/paged.mbt) in both modes,
  checking the entire frame, retired count, memory and lock release.
  Fetch tests split instructions at every byte with and without an
  executable successor page. Seeded block graphs revisit 32 entries with
  different budgets, direct and indirect branches, calls and
  split loads and stores. Half the graphs drop their decoded pages before
  the second pass. Set `PULMU_FULL=1` to exercise 2,048 graphs per mode.
* The PE tests run self-contained AMD64 programs at their image addresses.
  They compare the reference interpreter, compiled regions from both
  compiler targets, Tier 0 and live promotion at instruction boundaries.

The reference modules are test fixtures. The process image and CPU
workers contain no reference interpreter or switching path to one.

To compare the packed DLL snapshots directly with the reference CPU, run
`node lib/tests/pulmu-dll-differential.mjs build/pulmu-process` after the
Windows test build. This loads each verified pack, reads the actual
`pulmu.starts` section, then compares Tier 0 and the installed Tier 3 body
with the reference at every listed address. Each check uses budgets of
one and 23 instructions. The scratch address space has two data pages
and no OS services. The build separately compares the postprocessed
Tier 3 bodies against Tier 0.

For a local application pack, run
`node lib/tests/pulmu-dll-differential.mjs build/local-app --application`.
This reads the application routes from the packaged server worker. It
checks both Tier 0 and the installed Tier 3 module against the reference
CPU at every packaged entry with the same two instruction budgets.

These tests cover the CPU at the entry point. The fixture loader supplies
a writable mapping and a zero return address in place of Windows startup.

## Generated code

Use `buildCompilerImage("wasm-gc")` or `buildCompilerImage("wasm")` from
[the build helpers](runtime/js/build.mjs) for a standalone
compiler. This also binds the optional synchronous profile reader.
Pass the resulting bytes through `new WebAssembly.Module(bytes)` to
[Compiler](runtime/js/compiler.mjs) or [FlatCpu](runtime/js/flat.mjs). The
compiler takes a snapshot of the instructions. Call `load` again to replace
it, even when new bytes are mapped at the same address. For a paged CPU,
use `buildPulmuCompiler()` to package the compiler and execution image
together. Both compiler targets use the same execution ABI.

Generated modules import `env.memory`. Paged calls use shared Memory64.
Floating-point regions import helpers from the execution module, or
from `compiler.arithmetic` in flat mode. These helpers use the same MoonBit
arithmetic as the reference interpreter. For an adjacent SSE binary32
result and status pair, a
complemented descriptor requests the status in the upper 32 bits of
the result. For scalar SSE and packed binary64 arithmetic the emitter
uses Wasm directly when precision is masked and sticky, rounding is to
nearest and the data cannot raise another exception. Binary64 fallback
and standalone x87 operations keep the separate metadata call.
The [x87 expression planner](compiler/optimize/x87_single.mbt) tracks push and
pop locations relative to the incoming TOP. A closing store or comparison
overwrites C1. With masked exceptions, exact inputs and a checked stack,
the [Wasm emitter](compiler/backend/wasm/x87.mbt) can keep binary32 values in locals.
An adjacent irrational constant load and popping store select between
precomputed destination words using the control word. The popped cell
keeps the full 80-bit value, even for a binary32 store. This also records
the store's rounding direction in C1 and sets the precision flag.
Binary32 arithmetic additionally requires 24-bit precision, nearest
rounding and a sticky precision flag. A failed numeric guard resumes the original
instructions just after the last committed store, or at the start of the
expression if no store succeeded. A store that changed code exits after
committing the result and all popped register images.

A [PE32 x87 window](compiler/backend/wasm/x87_window.mbt) with at least
two intermediate binary32 stores can select a direct arm once for the
whole expression. Under a live private lease the emitter checks each
register range against the writable page index. Absolute binary32 reads
can also share a probe per fixed virtual page, including a matching
readable tag when the page is absent from the index. A fixed operand
must fit entirely inside one page. Only the translation is shared, so
an earlier write through an alias is visible to the next read.
Both arms access memory in program order and share the recovery
point after each store. The direct arm can reuse a stored word when no
partial write or potentially aliased base intervenes. A narrower input
bound is still checked. The compiler reports the number of these
windows and reloads as `orderedX87Windows` and `forwardedX87Loads`.
A short PE32 baseline can reserve the lease for a run of six or
more consecutive x87 operations with at least three binary32 stores.
The shared compiler keeps its batching policy for self loops. The
synchronous path checks the same lease and falls back to its existing
per-operand translations whenever the group cannot be proved.
For two-page repairs, the same direct arm also requires zero bases
for the affected segments. A miss uses the complete segmented addresses
and checks both pages of each crossing in the original order.

A dense PE32 loop with a [fixed stack layout](compiler/optimize/region_x87.mbt)
can keep popped images in locals across iterations. Each block must
restore the incoming stack height at its boundary. A loop that owns
all its temporaries can defer their physical tags until a partial exit.
A self edge can also update or pop a caller operand. These layouts
(`callerX87Frames`) check the caller's physical tags and normally
update them at each committed group or store checkpoint. Unsupported
operations that access raw cells or observe tags reject the layout.

If every checkpoint preserves TOP and occupancy and no other label
can reuse an accumulator as a scratch register, the JIT reconstructs
the changed tags from the last committed significands (`deferredX87Tags`).
For a single expression in a single block with an invariant control word,
a pending image proves its first successful trip. Later trips may reuse
the control and occupancy checks (`hoistedX87Guards`). Each operand
still has to pass its address, precision and range checks.

When every group in such a frame uses binary64, including groups at
other public entries, the JIT can keep binary64 words until recovery
(`wideX87Frames`). The runtime still checks the control word, input
representations and rounding. Mixed layouts keep the binary32 encoding
and expand wide results immediately. Each new invocation starts with
the caller's actual TOP and an empty mask of pending images.

For [binary64 arithmetic](compiler/backend/wasm/x87_wide.mbt) with
53-bit precision, nearest rounding and masked exceptions, a residual
determines whether the hardware result is exact and whether its
magnitude rounded up. The JIT tracks a new PE locally until a store
succeeds or the expression completes. It computes the direction only
if the last arithmetic operation must publish C1. A retry after a
store keeps the flags from that store and discards later changes.
At 64-bit precision an inexact operation still retries in the extended
handler. Exponent boundaries and unsupported operands retain the
same recovery path.

The [PE32 self-loop planner](compiler/optimize/float_trip.mbt) can
combine integer index updates and x87 products and sums on this layout.
Both synchronous and worker baselines require an active private
mapping lease, an empty stack, 24-bit precision,
nearest rounding, masked exceptions and sticky PE. Input bounds and
exponent propagation rule out exceptional intermediate results. Before
a backedge commits, all accesses must hit resident private pages.
Dword fields with equal
register coefficients can share a translation when the complete
interval fits in one page. A [shared planner](compiler/optimize/trip_memory.mbt)
for these loops, guarded updates and call chains forwards a proven
dword store to an exact reload, including the rounding of a binary32
store. It checks possible aliases against translated physical ranges.
A partial overlap, a failed probe or the final
iteration resumes at the public loop header. The last committed trip
supplies flags, x87 instruction and operand pointers, popped images
and the exact transfer count.

Each CPU creates its own
synchronous compiler on demand. A [read-only port](runtime/dispatch/view.mbt)
supplies code bytes, visit counts and observed branch targets from the
same validated generation. Background compilers receive page-relative
hints with each job. Paged regions additionally import `env.page`. The memory's
maximum comes from the memory descriptor supplied by the caller. Paged
entries use `f(frame, origin, epoch, argument, budget) -> retired`.
These are five i64 arguments and one i64 result. Origin relocates the
code, epoch identifies the validated snapshot, and the entry argument
is private to the selected body. A plain entry accepts zero. The same
type in flat mode takes data offset and size in place of epoch and
argument. Only committed instructions count. The frame holds the slots
from [the IR](compiler/ir/step.mbt), then a stop reason, a fault address, a lock pointer and a stripe mask.
ABI 5 includes segment selectors and bases, floating-point control and status,
the physical x87 stack and both halves of YMM registers. Only slots
used by a region are transferred to Wasm locals.
FlatCpu validates the host mapping and keeps the frame separate from
guest storage. A zero budget changes neither registers nor guest memory.
Indirect targets are linked on demand, including modified return targets.
The single mapping interface is for CPU tests and isolated functions.

Tier 1 compiles the decoded steps in order. With the live interpreter
and `deopt: true`, it checks the budget once per block and removes
overwritten values between fault and store boundaries. A short budget
resumes in the interpreter at the committed block entry. For paged memory,
Tier 1 caches the stripe with each translation and checks that the full
operand fits on that page. A split resumes at the faulting instruction
before either translation. Repeated splits replace the responsible
entry with a version that handles both pages directly.

At a direct branch, Tier 1 can skip register and flag results that the
destination overwrites before reading them or reaching a possible fault.
This requires enough budget for the destination block. The other arm and
short slices still see the complete state. A comparison against memory
always checks the address and reads the operand before the branch.

Within a block, a single page check can cover several loads or several
stores separated by integer operations that cannot trap. Each access
keeps its original width and register inputs. A change to the base or
index ends the group unless it is a tracked stack adjustment. A split
or a store through an executable alias resumes at the first instruction
in the group, so the interpreter can stop at the exact fault or refetch
the next instruction after a write.

Use `{ tier: 2 }` for local
SSA, constant folding, value numbering and dead value elimination. A
fragment can have memory effects only in its first instruction. A
short instruction budget uses the original steps for the last prefix.
At every exit the frame still contains all architectural values.

Use a distinct frame for each worker. For concurrently accessed data,
pass the same `lock` offset to all FlatCpu instances sharing that mapping.
Reserve a zeroed, four-byte aligned word outside the data and frames.
The shared mode serializes guest memory accesses, holding the word
across an entire locked read-modify-write. This also covers operations
that span an alignment or page boundary. Raw users of the generated
module set `shared: true` at compile time and put the lock address in
the `LOCK` slot in [the frame layout](runtime/js/flat.mjs). Omit it only for
single-owner data. The flat reference interpreter uses private storage.

### Tier 0

Pass `{tier: 0}` to `PagedCpu` for interpretation alone. This mode ignores
JIT thresholds and shared code offers. The same [generated loop](compiler/backend/wasm/tier0.mbt)
handles warmup, interpreter-only execution and precise exits from compiled code.

When an entry first runs, the [decoder](tier0/decoder/decode.mbt) reads a private
page snapshot and up to 14 executable bytes of the next page.
A [bounded cursor](tier0/decoder/decoder.wat) handles prefixes, ModR/M, SIB,
displacements and immediates. Both decoders use the x86 opcode definitions.
The planner stops at a control transfer, terminal event, decode error
or the end of the starting page. Each entry has an independent visit
count. Overlapping entries share a limit of 4,096 prepared instructions
per page. Reclaiming the instruction sequences at this limit preserves
heat, observed targets and branch counts.

When changing active pages, the runtime [checks for a sweep](runtime/js/paged.mjs)
every four seconds. The [engine](runtime/dispatch/registry.mbt) drops decoded pages
that went unused for a full interval, including their operands and local
branch history. Visit counters and installed JIT entries survive a sweep.
Parking a CPU can drop all its decoded pages immediately. Neither operation
changes when code is checked for writes and mapping changes.

At build time the [generator](tier0/emit/handler.mbt) feeds representative
[instruction forms](tier0/generator/prototypes.mbt) to the shared IR lifter.
It emits straight-line Wasm for each distinct body. The linked execution
module includes a private function table and a sorted index of forms.
Tier 0 never constructs IR or interprets a second instruction language.
The compiler still lifts actual guest instructions for Tiers 1 through 3.

[Preparation](tier0/prepare/prepare.mbt) encodes each instruction in three
64-bit words. Common operations execute inline in the generated loop.
Other instructions point to [bound operands](tier0/prepare/handler/bind.mbt) with
the handler index, next PC, register numbers, addressing fields and
immediates. The handler reads the live frame, checks the complete access
and commits the effects for one guest instruction. A split access on an
inline path can also invoke that instruction's handler before committing.
Overlapping blocks share records by byte offset. The [code snapshot](runtime/dispatch/pages.mbt)
owns these records until invalidation, including when individual entries
have been promoted. A record holds no frame pointer or translated address.

The [i386 tape](tier0/README.md#prepared-i386-operands) wraps the complete
32-bit offset before adding the current segment base. Consecutive dword
transfers can share one page check. A short slice or an address wrap
resumes one instruction at a time. Use [paired interpreter runs](tier0/README.md#comparing-two-engines)
to compare execution time and count handler attempts separately.

A short slice can stop between any two instructions, including a flag
definition and its conditional jump. A fault leaves the PC at the first
unretired instruction. A write through an executable alias ends the slice
at a committed boundary. Contiguous stack and register transfers can
share a single lock on a validated versioned page. If the check fails,
the CPU handles the original transfers individually. Guarded arithmetic
uses precise helpers when rounding or observable exceptions require them.
An unmasked SSE exception leaves the destination and MXCSR untouched.

The [VEX decoder](x86/decode/vex.mbt) handles packed integer arithmetic and
logic, packed floating add, subtract, multiply, divide and square root,
vector moves, byte permutations, immediate shuffles, unpacking and the
two vector clear instructions. It leaves other extensions to the usual
unsupported-instruction exit. Guest feature reporting is unchanged.
The [lifter](compiler/ir/vex.mbt) uses two 128-bit operations for a 256-bit vector.
It checks the complete memory range before either half can commit and
tests the union of newly raised exceptions against the original MXCSR.
A VEX.128 register destination clears its upper half. Legacy SSE retains it.
The Wasm emitter keeps up to eight packed intermediates in vector locals
and extracts individual words on demand. Signed dword to double conversion
is exact and requires no floating-point status calls.

For a [loop on a single data page](tier0/prepare/batch.mbt), Tier 0 can reuse
one translation and lock across several visits. Before each batch the
planner checks the static span, permissions and mapping. The generated
loop rechecks each effective address, even after a load changes the
base register. It publishes before a page miss or callback, on exit and
periodically on back edges.

For a register-only countdown, the [induction proof](compiler/ir/induction.mbt)
can summarize complete iterations up to the budget or promotion boundary.
A short loop with independent updates can finish in Tier 0 after its
first observed back edge when the whole countdown fits in the slice.
The last iteration executes normally to reconstruct the flags. The
profile includes the summarized iterations.

With a positive `warmup` value and a JIT tier, entries start in the interpreter and become
compilation candidates after that many visits. A warmup function can also
choose the threshold from the number of local baseline compilations.
The Windows adapter starts with 48 visits. It waits for 192 visits after
8 requests, 1,024 after 32 and 4,096 after 128. The initial threshold
still applies to the number of distinct entries needed to recognize a
repeated sweep across a page of similar routines.
With the browser's shared page registry, CPUs report batches of visits
to a bounded table keyed by page contents, mode and offset. After the
first 64 visits, updates back off to at most 1,024 visits per batch.
Long or expensive prepared blocks can qualify earlier on the later parts
of the ramp. A table collision can only change when to request code.
At thresholds of at least 1,024, the adaptive worker policy checks the
decoded operations after 128 local visits. When the queue is empty it
also credits the work of up to three distinct successors on the same
page. Each must have at least half the root's visits. Conditional jumps
need 16 observations with one arm taken at least 75% of the time.
This estimate changes the request time only. The shared visit table and
Tier 2 block weights still measure the actual work of each block.
The same threshold delays the first invocation of a
large precompiled DLL page (16 or more entries), since Wasm engines can
compile the entire page on that call. Promotion links all its entries
at once. Small modules and upgrades to running code still link eagerly.

### Asynchronous Tier 1

In a browser, the CPU snapshots the hot entry offsets, repeated local
destinations and the last two observed targets of each local indirect
branch. The [broker](tier1/baseline/broker.mjs) sends the immutable
fetch window and these hints to the [compiler pool](runtime/js/scheduler.mjs).
It gives live Tier 1 requests priority over speculative optimization.
Workers translate at an arbitrary base with no guest memory or register
imports. Baseline jobs can share work if the complete fetch window,
execution mode and memory layout match and the job covers the requested
entries. Profile predictions affect layout and guarded fast paths. Each
CPU still validates the actual result. The broker retains up to 128 recent
results within an 8 MiB budget. The scheduler prefers idle workers that
have handled the same page. A worker reuses decoded steps only after an
exact byte, mode and address check and resets guest observations per job.
On the second pass over a regular sequence of blocks the worker can
verify the sequence from its offsets and original bytes. One marker
distinguishes these first-pass observations from repeated branches.
Private templates stay with the CPU that verified their bindings. An
individual PC can still be promoted from the original page bytes. Its
private origin and argument survive a subsequent fallback. If a
hot call or return crosses a page, the CPU can emit a private region
including the other page's instructions even when its translation is
still pending. It borrows only the original image at the same epoch.
The broker runs `WebAssembly.compile` separately for locally emitted
modules. A hot region can then be optimized in one job with up to eight
immutable fetch windows and 128 roots relative to a common origin.
Each entry checks all dependencies. Private regions never enter the
single-page cache.

A freshly generated Tier 1 module can incur additional browser compilation
cost on its first call. The compiler worker instantiates the new module
with an empty, zero-maximum Memory64 and calls the entry with zero budget
before delivering it. Generated paged functions return zero before the
first frame load in this case. The worker has no guest memory and its
preparation imports reject every service call. A real CPU still validates
the snapshot and binds its own imports at installation.

The `generation` rows in the timing report count `preparedModules` once
per compiler job. `entrySetupMs` includes the temporary instance and its
first call. It is part of `browserMs`, so adding it to that column would
count the same work twice.

The broker starts one compiler alongside the guest and reuses it for
the first request. The CPU does not wait for the worker to start.
While a request is pending, its entry cells keep the prepared Tier 0
paths active and suppress duplicate requests. At a committed step a
pending CPU checks for notifications and can end the slice early.
The execution worker queues the result until the next committed CPU
boundary, where the owner validates the page and any private dependencies
before linking. A replacement mapping cancels the old subscription.
A later Tier 1 result cannot displace a higher tier or a host entry.
After a compiler worker failure the CPU can emit locally and still ask
the broker to compile Wasm. Embedders without a broker use the synchronous
path. An explicit Tier 0 CPU ignores both paths.

A Tier 1 job with automatic promotion can include a
`pulmu:advice` section for up to 128 blocks. Its optional `p(i32) -> i64`
reader reports completed transfers in the same order. The low word is
the visit count. For a conditional branch with two literal successors,
the high word is visits plus taken branches. A PE32 conditional can
select the displacement first and relocate only the chosen target,
including a wrap at 4 GiB. The local link can reuse the comparison
that recorded this vote. A loop that summarizes multiple trips counts
the committed trips and adjusts its last vote for the actual exit.

When return profiling is enabled, a zero advice word immediately after
a profiled RET row reserves a second counter for a candidate return PC.
The high word of the row holds the surviving vote margin after pairs
of different addresses cancel. A tie supplies no target. Other rows
without a conditional or return vote leave their high word zero.
The instance owns the counters. The CPU reads them on promotion and
when joining two separately promoted regions.
Tier 1-only launches omit both the reader and the counters.

Version 1 identifies each entry by a 12-bit page offset. Version 2 uses
the entry's index in a private multi-page request. A hot entry can move
to the front and change the origin page at promotion. The CPU reorders
the indices for the new request before the compiler looks up each PC.
This keeps equal offsets on different pages distinct. These profiles
remain private to the worker and do not enter the shared page registry.

When a later Tier 2 join uses entries from independent page promotions,
the CPU looks up each retained Tier 1 reader by its instance's recovery
binding. It translates offsets from that reader alone into the new
entry order. Releasing the binding also lets the reader be collected.
An absent row leaves the compiler's normal checks in place.

For single pages the registry checks the module, offset, instruction count
and guard history before passing the observations to Tier 2. These
weights can select existing optimizations. They cannot grant access,
create a successor, or replace a proof. They stay out of the cache key
and persistent history.

With a matching Tier 1 summary, at least 32 visits and no recorded
guard failure, Tier 2 can reuse the record proof for a block of reads
or writes. It can also cover part of an integer block, for example a
sequence of field loads before a return through the stack. It requires
at least two remaining checks and skips loops that already batch stores.
On a hit, readers validate the page generation before committing results.
Writers hold one stripe for the proven span. A split, a permission miss
or an unstable read resumes at the same fragment in the ordinary path.

The cost estimate for Tier 2 promotion uses the original compilation
time even when several CPUs share one physical job. A first job can
include lazy worker initialization. Both baseline scheduling and
promotion cap the predicted cost at 4 ms times the square root of the
entry count. Traces keep the actual compilation time, with queue and
delivery time tracked separately. The default estimate assumes an additional
eighth of a nanosecond saved per retired instruction. A paged embedder
can supply an explicit instruction count with `promoteAfter`.
Recurring transfers can join functions of the same tier without resetting
per-entry promotion budgets. At a guard failure the interpreter resumes
at the failing instruction. Repeated misses can restore the previous
baseline for that PC. A split access can require a full memory handler.
For long loops, a bounded trial compares median time per instruction
before and after promotion. Sustained slowdowns over 25% can restore
the previous baseline at the next slice boundary. Short calls do not
read a clock. Restored entries keep their rank to suppress redelivery.

When a long call ends a quantum on another entry of the same baseline,
the page worker can request that continuation as a separate Tier 2 root.
It must belong to the same verified module on both sides. A ready upgrade
can end the browser slice after the current 50,000-instruction quantum.
For shorter cooperative slices, `cpu.run(total, prefix, epoch)` accepts
the count returned by `warmChain` after a partial budget. A budget stop
resumes at the committed PC with `total - prefix` remaining. Fault and
guard exits still go through their normal handlers. A remap invalidates
the old loop before the next fetch.

### Reusing observations on the next launch

With automatic promotion enabled, the browser can retain file-relative
entry offsets, local indirect destinations, pairs of joined entries,
estimated work and compilation cost, and the results of promotion trials.
The [history](runtime/profile/history.mjs) groups observations by
application and mapped image. Writes are batched. Only a matching
executable window from the mapped file can supply a record. A new
compiler may reuse positive hints, while a guard failure or slow trial
suppresses that PC for at most seven days on the same compiler.

The page registry merges up to 128 block observations per verified
window. It counts each CPU subscription once per block. Two different
leading indirect targets cancel the bias. A changed hint also discards
that vote. On a later launch the same compiler can use these weights
to lay out a baseline for up to seven days. A new measurement replaces
the old one. A failed trial retains its work estimate without the old
branch preference. A measured speedup can raise replay priority by at
most 50%. Neither the counts nor the estimates authorize an entry.

The next launch starts at most two speculative baseline jobs at a time,
up to 64 pages per image and 128 per launch. An active request can join a
matching job. Cached Tier 2 pages and application packs take precedence.
Matching entry metadata, compiler build, complete input bytes and Wasm
are checked before linking a cached module. The normal CPU can always
continue without IndexedDB. The [page cache](runtime/memory/page-cache.mjs)
retains up to 1,024 modules (256 KiB each) and 2,048 page histories. It
evicts older records in batches. A Tier 1-only benchmark bypasses this
learning path.

A compiler worker returns code to the guest immediately and sends a
separate acknowledgement when its cache write settles. The [profile
writer](runtime/profile/writer.mjs) tracks active batches and submits
any remaining observations when the last process exits. The browser
[broker](../lib/browser/server-worker.js) waits up to two seconds in
total for these writes before reporting the exit. It can lose hints
or cached code if storage stalls. The broker does not wait for
unfinished compilations.

### Parking idle workers

In the Windows adapter a long wait can outlive the browser
worker that started it. After one second, an idle x64 secondary thread
can release its worker at a top-level thread-pool wait or a non-alertable
single-object wait. The Wine server still owns the original deadline,
object and thread. A reply starts a fresh worker with the same register
file, TLS, stack pointers and CPU accounting. It gets a new notification
counter and subscribes to shared code again as it runs. A resumed thread
keeps its worker for ten seconds of inactivity to avoid repeatedly
creating workers during bursts of work. Nested calls,
active leases, private I/O state and traced threads keep their workers.
No guest thread is terminated or assigned a new ID by this mechanism.

### Memory access

The execution module provides typed helpers for mapping, loading,
storing and acquiring the same memory locks used by the JIT.
The Windows adapter distributes accesses across a cache-line-aligned table.
Paged embedders using that layout pass the same byte mask in `lockMask`
to every CPU sharing the address space. A zero mask uses one lock. The
physical frame determines the stripe even for aliases. Split accesses take
two distinct stripes in ascending order and release them in reverse order.
The table size affects contention only.

Use `versionedLocks: true` for an array of zeroed, eight-byte aligned
64-bit locks. All CPUs and host atomic helpers sharing the table must
use the same mode. The low bit marks an exclusive operation. Release
advances to the next even generation, saturating at the last even
value. The interpreter and generated code can consume a single-page scalar read if
the same unsaturated even generation surrounds it. Tier 1 can also
validate a complete single-page XMM load this way before using either
half. A conflict or a split read takes the ordered locks. Locked operations
always use the exclusive path. Generated page keys
include the sharing mode, so modules compiled for four-byte words
cannot enter a versioned process.

When a read-only Tier 1 loop checks one invariant group of fields,
it can reuse the sample on the next trip if an atomic read still sees
the same unsaturated generation. A change ends the inner loop after
the current trip. A sample taken under a lock is good for one trip
only. Even without a change, the loop periodically reads the fields
again at the regular publication interval.

The Windows host certifies a sole guest thread under its mapping read
lease. Only that invocation can select a worker-local CPU whose baseline
modules omit the data locks. These modules never enter the page registry.
The same CPU can skip the stripe for an interpreter move that hits a
private data translation with the requested permission. Cache misses,
split operands, locked operations and imports of incoming shared modules
keep the usual synchronization. Registering a second thread requires the mapping writer lease,
and even a suspended peer selects the synchronized CPU on the next call.

On a synchronized Windows CPU the dispatcher can also claim exclusive
access for a chain of at most 50,000 guest instructions. It atomically
changes the sole mapping reader count from 1 to −2 when no writer is
waiting. New readers and writers wait until the owner restores the
count to 1. Only a private translation hit with the requested permission
lets the shared move helper skip a stripe. A blocking broker callback
ends that privilege before it waits. The dispatcher releases the lease
on exit and skips the next 32 attempts if the release woke a peer.
Other hosts leave this mechanism disabled.

A nonzero entry in the optional PE32 `lowPages` index certifies exactly
one aligned 4 KiB page of resident, private, dirty read/write data. The
mapping writer excludes image and section backing, executable aliases,
borrowed pages and write watch. A zero entry conveys no permission.
An access of width `n` at `address` can use a page at `base` only when
the unsigned 64-bit difference `address - base` is at most `4096 - n`.
Compute the effective address with the guest's address size first.
Keep any segment base in the full address. A crossing operand still
needs validation of both pages before its first store.

A private PE32 scalar load can use a readable frame tag on a miss in
the writable index. The tag must certify the full effective address and
the whole operand must fit on the page. The load returns only its value.
A later store still checks its own permission. Reusable read/write spans
and in-place updates still need both permissions.

A PE32 floating-point path can also read an absolute constant that
has no entry in this index. With an exclusive lease, the frame cache
must match the full virtual page, include read permission and supply
an aligned physical frame. Otherwise the ordinary metadata probe runs.
This shortcut grants no permission to write the page.

The lease pins the mapping generation. A block may carry a translation
across an edge only while the same exclusive lease remains live. At a
join, check the incoming page and range on the edge actually taken.
Neither a register name nor a successful check on a sibling edge proves
access. A callback can clear `leaseTags` before returning to the same
body. That body cannot renew the lease. A later invocation starts
without local proofs, even if it observes the same guest PC or virtual
page. Checks for a change to executable code remain independent.

For an unlocked PE32 read-modify-write with one scalar load and
one store to the same bytes, the exclusive reader can use this index
for the whole instruction. There must be no possible fault, callback,
second address or control transfer between them. A missing entry,
a revoked lease or a split uses the usual translation, writer stripe
or precise restart. The fallback saves an even stripe generation,
so a private update can use the value one to skip just that release.
Explicit LOCK and implicit memory XCHG keep the ordered path.

A private PE32 loop with two exits can combine a read-only test and
a conditional block that updates up to three scalar operands. For
example, a stream reader might copy one byte, advance a cursor and add
to a checksum. The loop can translate invariant fields before entering
but still reads their values on every trip. The first branch must
select the update block before any of its guest data is read.
If a later read has an unresolved overlap with a pending store, or a
probe fails, the public header executes the uncommitted trip in order.
For a bounded table index, SSA can prove that every possible byte of a
load falls in one known page. The loop probes that page once and adds
the translation delta to each new guest address. A byte table and a
dword table can share the probe. The values themselves remain mutable,
including through a second virtual address.
Read-only operands can also use a live readable tag when the writable
index has no entry. A translation shared with a later store needs write
permission from the start, including when the first operation is a read.
A member on a neighbouring page checks its own access independently.
Only a completed backedge writes the bytes, debits the budget and
contributes to transfer counts. Both exit paths retain their original
labels and precise flag results. The private loop releases any inherited
stripes before its probes and holds none across the backedge. It can
therefore use the remaining dispatch budget beyond the normal periodic
stripe release, still within the same mapping lease.

When no dedicated array or record loop applies, a PE32 integer
[self loop](compiler/optimize/branch_trip.mbt) of 4 to 32 instructions
can use the same protocol with up to eight loads and eight stores.
Each load can supply a new base or index, even after an earlier
store. The compiler first checks one dword in a group of neighbouring
fields. For a changing base, a field on another page gets its own
translation. Such stores must keep separate physical overlap checks.
A single operand split between pages resumes at the public header.
The last iteration still executes the original branch and exit path.

A [Tier 1 call chain](compiler/optimize/word_path.mbt) can cover up to
nine blocks and 68 instructions on one PE32 code page. The compiler looks
at loop headers before inner helpers, even if it discovered a callee
first. Calls must have fixed targets. Each internal RET checks its actual
stack word, including earlier writes through aliased pointers. A memory
PUSH reads its source before checking the new stack slot. A short budget,
revoked lease, split access, uncertain partial overlap or changed return
leaves the uncommitted work to the original blocks. The scalar entries
also remain available to unrelated callers. Inside a helper the chain
can follow a forward jump or a test preceded only by reads, register
work and pushes to the new stack pointer. It prefers fallthrough
when both targets are present. At up to four tests a different result
can commit the prefix through the branch, including its stack writes,
flags, budget and transfer counts, then dispatch to the actual target.
All other misses use the original blocks. A loop can reuse invariant
translations while reloading mutable data.

A call to a fixed target outside the compiled graph can leave a useful
loop in the caller. A second pass considers up to eight blocks and 40
instructions from its return address to the same CALL. The path must
contain a conditional and must use blocks still available after local
chains have been selected. The CALL pushes its actual return address and
leaves for the callee. The optimization assumes nothing about its RET.
A different branch retries the original caller blocks before any state
is committed. The `directCallChains` metric counts both kinds of chain.

A straight PE32 block can group scalar and packed integer work over
two to five independently translated spans, including the return stack.
The [address analysis](compiler/optimize/array_walk.mbt) admits up to 80
instructions in synchronous and shared Tier 1 code, or 20 in two-page
repairs. Each span must fit on one page. A 16-byte transfer needs two
matching halves and any required alignment must hold at every use.
The fast path checks the lease, segment assumptions and fuel before
committing. If a load could move above a write to a different span,
their physical byte ranges must be disjoint. A failed guard preserves
the original block and its short-budget behavior.
The same order test applies to private PE32 loops. A trip reads its own
inputs again after the previous stores commit. If no read passes a store
to another span, even converging or overlapping source and destination
ranges can continue to the next page or budget limit. A reload that
would pass a possibly aliased store still requires physical separation.

A private loop can combine MOVUPS, shuffles and packed integer work
with register ADDPS, SUBPS, MULPS and DIVPS. It tests round-to-nearest
and the precision mask once per run. Each operation checks all four
lanes before any stores commit and updates the sticky precision bit
even if the destination is overwritten. Completed iterations retain
all register and flag results. A failed lane check restarts the current
iteration in instruction order, so earlier stores in that iteration
still precede a fault.

Scalar SSE arithmetic and conversions can join these private PE32
loops when rounding is to nearest and the precision exception is
already sticky and masked. A loop converting only signed dwords to
floating point can also prove exactness per input between −2²⁴ and
2²⁴ inclusive. Out-of-range inputs resume through the checked path.

The [scalar emitter](compiler/backend/wasm/float.mbt) also checks the
range before using a trapping Wasm conversion from a single or double
to a signed dword. Truncation ignores the rounding direction. The
rounded path checks for nearest mode. A conversion back to the source
format detects inexact results when the precision flag matters.
Subnormals, exceptional values and uncertain endpoints use the full
evaluator, including the invalid conversion result and exception flags.

A prologue may supply the pointers to a long unrolled copy. If the
whole block fails the proof, the [planner](compiler/optimize/loop_body.mbt)
tries one section of at least eight checked fragments that saves at
least four probes. It uses the original instructions to prove the
section again with its new inputs. A miss resumes at the first fragment
in the section, preserving the completed prologue. `privateRecords`
counts selected sections and whole records, `privateSpanBlocks` counts
whole multi-span blocks, and `privateChecksSaved` includes both.

A wide PE32 baseline can bind one range of dword fields to a stack or
object register that no label in the body writes. The compiler requires
at least three checks across two or more labels with the same 32-bit
address mask. It checks the whole range on the first field access,
even after direct entry into a later label.
The index must certify a private, readable and writable data page.
Later accesses use the saved pointer and a constant displacement while
`leaseTags` is live. If the range spans pages or wraps, each field
takes its own checked path. Merely entering a label never grants
access to a field outside the validated range.
A failed check recomputes the original guest address so that the
first failing instruction reports its own fault.

Baseline loops may retain a versioned stripe across ordinary stores
and sample reads of another stripe without waiting. Several independently
entered blocks can share one observed Tier 1 module. The compiler tracks
which blocks can receive a held stripe along direct edges from a
multi-block loop. A predicted return to an indirect call also keeps the
callee in that set, even if newer targets displaced it from the call's
two-entry history. Outside that set a store loop keeps ownership only on
its self edge, leaving unrelated blocks free to use compact memory
helpers. In such a mixed module a jump to an unpredicted entry releases
the stripe before lookup.

When a loop reads and writes one array using the same base register,
index register and scale, it can reuse the general translation bank
across blocks. Each access still checks its page tag and permissions.
PE32 code can also keep separate banks for a stack and independent
record streams in ordinary blocks and two-page repairs. To select
a bank the compiler looks through the 32-bit offset mask and the
segment-base addition. The actual probe uses the complete linear
address and separate read and write tags. A bank collision costs
another translation.

A multi-block loop that reads and writes fields of one unchanged
record can bind its translation once per invocation. The whole range
must fit on one page. A cached lease must cover both read and write.
On a miss, each operand takes its usual permission and split checks
until the read and write translations agree on the page and host frame.
Back edges still publish the stripe periodically, and a write through
an executable alias still ends the invocation.
For a short pair of blocks on one code page, a fixed jump and a return
edge can share an inner loop while the CPU owns that stripe. Both
original entries handle shorter budgets and uncached accesses.

For loops writing both stack and data, a nonblocking exchange can
acquire a second stripe.
When the destination follows a pointer loaded from memory, Tier 1 may
track several data stripes in a sliding 64-bit mask instead. Each bit
corresponds to an acquired lock at its exact physical stripe. Moving the
window releases the old set. Every loop releases all its stripes before
a page callback, a blocking acquisition, a barrier or any exit.
Backedges periodically publish
even in a polling loop, independently of the remaining CPU budget.

### Dispatch and frame ownership

The [Wasm dispatcher](runtime/dispatch/dispatch.wat) resolves the current PC against
a generation-checked link cache. One Memory64 frame stays authoritative
across every Tier 0, Tier 1, Tier 2 and Tier 3 call. The dispatcher passes
its address through the common five-argument ABI. No transition copies
banks into a separate interpreter register file. A compiled body can
use Wasm locals internally and must publish all live state on exit.

Each refill determines whether a call needs a promotion charge, a
timer or a shorter polling budget. A single bit lets the same loop
call a validated target with the full remaining budget when all three
can be omitted. The next edge still checks the stop reason, the live
code epoch and the actual PC. A new installation clears the link.
Publishing a new promotion balance clears the shortcut as well.

The Windows host keeps this frame in each guest thread's
[register file](../lib/process/cpu.h). General registers, XMM and YMM
halves, and x87 registers stay in place across service calls. Only Windows
contexts and exception delivery need the packed status flags. The thread
also owns its private translations. Under the mapping read lease, a change
of mapping generation invalidates both data and executable tags before
the next CPU entry.

`node dev/bench-pulmu-frame.mjs build/before build/after` compares
the fixed cost of a Windows process step between Pulmu CPU builds.
It uses WABT's `wat2wasm` to drive the process and supply a linked
Wasm body which updates several registers and consumes the full budget.
The timing excludes guest code and compilation.

A worker can enter validated links directly from process Wasm. A frame
change, pending upgrade or promotion returns control to the page
dispatcher. A partial chain passes back its exact count and original
epoch, including when the first memory guard fails. With
`follow: "observed"`, a compiled body can return to an already visited
Tier 0 page and resume compiled code in the same chain. A retained
snapshot from the current generation is required. First visits and new
compilation requests still go through the page dispatcher.

The optional `pulmu:layout` section records common entry loads, common
exit stores and the number of Wasm locals in four bytes. Indexed entries
append signed 32-bit offsets in label order. These labels select the
optional `j` entry with the same signature as `f`.

In a multi-entry JIT function, a slot with a single definition can stay
in the frame. An instruction reads or writes that slot directly.
Those accesses are excluded from the layout counts. The PC and
slots updated in a block with a self edge stay in locals. Parallel copies
read all sources before the first store, even when one destination is in
the frame and the other is in a local.

On Win64, a wide sweep of returning indirect callees can share a
baseline function even when their addresses are irregular. The compiler
compares each component of the static control flow, including memory
effects, and binds its origin and up to two 32-bit literals per entry.
Matching another page by its prefix only selects candidates. Reuse
requires identical fixed instruction bytes and a fresh decode and IR
comparison of each variable instruction. Other code compiles normally.
The function and bindings stay local to this CPU. Code changes still
invalidate individual pages, and channels that promote shared modules
retain the usual warmup and installation path.

For forward branches that update fields of one record, a live
template can check the full span and both access bits on entry.
It acquires the stripe at the first field access. Stack operations
keep their own translation, fault and code invalidation checks.
A failed entry guard resumes at the unmodified PC. Recurring failures
replace that entry without changing other copies of the template.

With observed branches and no pending higher-tier promotion, the
dispatcher samples exits between baseline functions. If a sampled entry
consistently reaches one other module, a small callee or return path can
join it at a CPU slice boundary. This emits ordinary Tier 1 code, with
the same indirect target checks and instruction budget. All entry pages
must be current and retain the other pages as dependencies. The combined
module stays private to this worker. Synchronous joins use absolute
addresses, while offloaded jobs use offsets from the triggering page.

The usual limit is 40 labels. With private path profiling enabled and
page promotions off, a PE32 worker can join up to 96 labels on the same
page if one side has at most eight. Both modules must still own all the
labels at nomination and delivery. A competing installation, a borrowed
label or an incomplete answer keeps the previous bindings. Larger pairs
remain eligible for path selection.
The baseline can link observed indirect targets and fuse a recurring
round trip across two pages. The latter module
stays local to its worker. It checks the generation on page transitions
and revalidates both executable snapshots, including any instruction
suffix on the following page, after a mapping change.

## Paged execution

[PagedCpu and PageSpace](runtime/js/paged.mjs) can execute directly from a
sparse virtual address space. Map aligned guest and host pages with
read, write and execute bits 1, 2 and 4. Use `space.write` for subsequent
host edits so executable aliases are invalidated. Each CPU owns its
frame and a cache of regions. A write through an executable alias ends
the region immediately after the instruction, before stale code runs.

An embedder may supply `{ memory, page, epoch }` instead. A lookup returns
an aligned physical frame, or -1n on failure. A write lookup may set bit
zero to indicate executable backing. On an epoch change, each page must
pass a fresh execute check and byte comparison before reuse, including any
bytes used by an instruction crossing the page boundary.
An optional `codeVersion` function returns the same generation as
`epoch`. The Wasm adapter checks it on every linked transfer, together
with the committed stop reason and destination PC. On a miss execution
resumes in the page dispatcher, with the remaining instruction budget.
An embedder with an aligned atomic copy of this exact generation can
supply its nonzero byte offset in `epochAddress`. The word must live
outside guest mappings, frames and locks for the CPU's entire lifetime.
Only the local adapter and private multi-page regions use that address.

Windows also supplies a typed `mappingEpoch() -> i64` under the CPU's
mapping read lease. A nonzero value must stay constant for the entire
call and advance along with `epoch()` whenever an executable mapping
or its permissions change. A successful `codeCurrent(base, epoch)`
must certify that the entire fetch window stays immutable for that
mapping generation. Only
then can a link survive unrelated writes to executable memory. Every
borrowed page must pass the same test. The CPU still checks the regular
code epoch on transfers and delivers the current value to generated code.

The Windows adapter caches successful private data translations on
the execution CPU. Each tag records read and write access separately
and names the physical page and its synchronization stripe. The CPU
can reuse a translation across slices. Mapping changes queue a flush
that runs before the CPU can use its next mapping lease. Sections and
executable aliases bypass this cache. Win64 warmup shares the JIT's
scalar and XMM helpers on versioned pages, with the exclusive access
rules described above. Split operands still check
both mappings before any write.

Windows supplies private x64 entries through `space.lookupBlock` for
short embedded DLL thunks. A hit still checks the loader binding,
execute access, relocated bytes and private service gate on every entry.
The CPU charges the move, jump and breakpoint separately. Windows still
dispatches the service, and the guest executes the return instruction.
These entries are never published to another process or persisted.

The embedder must keep mappings stable during each generated call and
keep CPU storage out of guest mappings. The read and write TLB entries
expire at the call boundary. This interface does not implement Windows
page policy, section leases or thread coordination on the host's behalf.

## Measurements

From the repository root, `pnpm bench:pulmu:moonbit` runs the nine AMD64
entry points on an isolated loopback page in headless Chrome with both
compiler targets and both JIT tiers. It also checks a shared-memory LOCK
operation followed by a SIMD add. Launch time includes compilation,
instantiation and execution. Browser engine caches can affect later rows.

`pnpm bench:pulmu:compiler` builds the same driver for native, linear Wasm
and WasmGC. It measures 2,500 new images of the same entry at different
addresses per tier and interprets five million instructions. It compares
the first module byte for byte, the total generated sizes and the final
accumulator and PC across targets. Windows peak working set is for the
whole process, including moonrun where applicable. It is not a measurement
of the compiler heap alone.

## Development proofs

With a supported SMT solver on PATH (tested with Z3 5.5.0), run
`node prove.mjs`. This runs `moon prove` on the flags and memory bounds packages. On Windows RC2, Why3
can mistake a long-path prefix for a directory. In that case the script
submits the freshly emitted WhyML to the same toolchain using normal
Windows paths. An unproved goal fails the command.

The contracts use mathematical integers with explicit operand bounds.
They check the carry and borrow of bounded unsigned addition and
subtraction including carry-in, even at the 64-bit boundary. The
executable comparisons avoid overflowing intermediates. The memory
contracts cover mapping and page boundaries, lock order, versioned
reads and scan lengths. The [budget contracts](runtime/memory/bounds/charge.mbt)
also check how many complete blocks fit before a slice or promotion
boundary, and how many countdown iterations may be skipped while
reserving the last flag update. The arithmetic performed by each
instruction, loop recognition, decoding and code generation require
separate validation.

No solver, proof harness or verification pass runs in a guest or as part of
a regular build.
