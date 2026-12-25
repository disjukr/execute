# Pulmu

Independent x86-to-WebAssembly engine under development in MoonBit. The module
has its own [MIT license](LICENSE). It does not import the Zig compiler or
kwemu. Execute offers an opt-in standalone process build. The existing engine
remains the default while Windows compatibility and performance are measured.

See the [optimization roadmap (한국어)](ROADMAP.md) for benchmarks and planned work across all four tiers.

Use MoonBit 1.0.0-rc2 (tested with `ca74ebe6d`) from this directory.

```sh
moon check --deny-warn
moon test --target wasm
moon test --target wasm-gc
moon test --target native
```

## Run the Windows process tests

From the repository root, with the normal Execute build tools and `moon`
on PATH, run `pnpm test:pulmu:process`. To keep a build and run the tests
separately, use the following commands.

```sh
node lib/build.js --pulmu-cpu --with-tests build/pulmu-process
node lib/tests/pulmu-process.mjs build/pulmu-process
```

Use a separate output directory for each engine. The standalone build
uses Execute's existing PE loader, virtual memory, services and Wine
libraries. It skips the kwemu build, the Zig CPU and the legacy AOT packs.
The build and CPU tests use Binaryen's `wasm-opt -O3` and `wasm-merge`.
The `execute.pulmu` custom section of `assets/process.wasm` contains an
import-free compiler. Its `pulmu.execution` section holds the live
dispatcher and Memory64 adapter linked at build time. The server sends
the compiled execution module to CPU workers. Each instance binds its own
memory, translation cache layout, epoch word and trace setting. Compiler
workers need no guest memory. The process test reads only that build, checks the
CPU imports and runs PE files including the UCRT, heap, dispatch and
Media Foundation fixtures. The tests need no installed Windows DLLs or
proof tools. Unsupported instructions report the guest module, offset
and instruction bytes.

Run `pnpm test:pulmu:browser` against the same build to exercise real
browser workers with a private Chrome profile on loopback. The suite
checks x64 and x86 Windows controls, multi-threaded execution,
synchronization, branches and UCRT math.
Set `EXECUTE_TEST_CHROME` if the browser is outside the usual location.
The process tests also run i386 programs through the shipped WoW64 host.
Run `node lib/tests/check.mjs build/pulmu-process` for the full common
process regression suite against the same artifacts.

## Launch a local Windows app

The development launchers accept `--pulmu-cpu` to build and reuse the
independent engine. Each engine has its own cache entry. To use an
existing test build, supply its directory with `--runtime`.

```sh
pnpm dev:godot --pulmu-cpu --manager
pnpm dev:godot --runtime build/pulmu-process --play --measure 10
pnpm dev:helltaker --pulmu-cpu --first-frame
pnpm dev:helltaker --live-cpu --first-frame
pnpm dev:helltaker --runtime build/pulmu-process --measure 10 --out build/helltaker-run
pnpm dev:chrome --pulmu-cpu
pnpm dev:apps --pulmu-cpu
pnpm dev:blender --pulmu-cpu --vulkan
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

To time the Win64 interpreter with the same settings used before JIT
promotion, add `--interpreter`. This mode disables DLL packs and background
optimization and raises the promotion threshold for the measurement.
To test standalone Tier 0 with no host leaf shortcuts, run
`pnpm dev:helltaker --tier0 --measure 3 --puzzle`.
Use `--pulmu-cpu --tier1` to include baseline compilation. Compare
`--tier1-mode worker`, `--tier1-mode module` and `--tier1-mode sync`
on the same runtime to isolate translation and browser compilation.
For a controlled comparison with a local kwemu build, run the following
from the repository root.

```sh
node dev/bench-tier1.mjs --kwemu build/kwemu-process --pulmu build/pulmu-process --browser --peer --interpreter --detail --rounds 5 add-mem load-linked store pushes jump-far f32 f32x4 scene-tree handlers-mixed startup-1 startup-8
node dev/bench-tier1.mjs --kwemu build/kwemu-process --pulmu build/pulmu-process --async --detail --rounds 5 --all
node dev/bench-tier1.mjs --kwemu build/kwemu-process --pulmu build/pulmu-process --async --peer --detail --rounds 9 field-read field-store record-loop scaled-loop
node dev/bench-tier1.mjs --kwemu build/kwemu-process --pulmu build/pulmu-process --tier0 --peer --browser --detail --rounds 5 add-mem load-linked
node dev/bench-tier1.mjs --pulmu build/pulmu-process --tiers --peer --browser --detail --rounds 5 hot cycle field-read record-loop
node dev/bench-tier1.mjs --pulmu build/pulmu-process --promote --peer --detail --rounds 5 --out build/promote.json hot cycle field-read record-loop
```

Use `--tier0` for the standalone interpreter without host leaf calls.
`--tiers` forces each synchronous compiler on the same PE with a fixed
48-visit threshold. Each tier still discovers its own regions.
`--promote` compares two asynchronous launches of the same Pulmu build
in Chrome. Only the second can promote hot entries to Tier 2. Both use
an empty page registry on launch, without DLL packs or a disk profile.
Check `tier2Retired` in the separate detail run before attributing a
difference to promotion. Short programs may finish before installation.
The JSON ratio is the second execution time divided by the first.

The field tests put arithmetic between neighboring loads or stores.
The record and scaled loops split the store and reload across blocks.
Use `--peer` to exercise shared memory with a suspended second thread.

The benchmark alternates the engines and checks the retired instruction
count. In interpreter mode a separate trace verifies that neither engine
entered generated code. In asynchronous mode it counts entries into
generated code and reports worker activity. `--peer` keeps a second guest
thread suspended while the main thread
executes. Compare the wall time to first dialogue separately from the
interpreter measurements since the application also waits for input,
workers and graphics.

### Paired Helltaker measurements

Use a local game installation and fresh runtime directories for each
compiler build. From the repository root, run

```sh
node dev/bench-helltaker.mjs --engine ref=kwemu=build/kwemu-process --engine base=worker=build/pulmu-process --engine opt=promote=build/pulmu-process --rounds 6 --repeat 2 --measure 10 --out build/puzzle
```

Each engine gets a new Chrome profile in each round. Launches within a
round for that engine reuse the profile. The driver rotates the order,
verifies two moves and writes paired ratios against the first engine to
`summary.json`. Each launch number has its own table. Use `--resume` to
finish or extend a matching experiment. Keep `--trace-pulmu` in a separate
experiment because tracing changes the dispatch path.

The `kwemu` mode uses kwemu JIT. Pulmu modes include `tier0`, `sync`,
`module`, `worker`, `promote` (automatic Tier 2), `aot` (packs with Tier 1)
and `full` (packs and automatic Tier 2). Only the last two enable packs.
For compiler contention experiments, append a worker cap to a background
mode, for example `--engine one=worker@1=build/pulmu-process` and
`--engine two=worker@2=build/pulmu-process`. Guest CPU pressure and the
queue length can still reduce concurrency below that cap.

With `--trace-pulmu`, the standalone CPU samples execution time at
irregular intervals inside the linked dispatcher. Run
`node dev/report-pulmu.mjs --timings --trace path/to/pulmu.json --limit 12`
to see worker totals, bodies by tier and image, and the time between
successive bodies. The report subtracts the average cost of a clock
read on that thread. An estimate multiplies the mean sampled interval
by the corresponding call count. Missing estimates have no samples.

The Tier 0 timing covers warm re-entry. Host calls, scheduling gaps
between slices, page discovery, compilation and installation are outside
the sampled intervals. Transfers include dispatcher accounting in the
instrumented build. AOT totals include host shortcuts, which have their
own image rows. Compare the sample counts before drawing conclusions
about small differences. Worker times overlap and can include stalls.

### Local application packs

After a traced launch, select hot executable pages from an application
and its DLLs. Use the same runtime that produced the trace. For example,
from the repository root, run

```sh
node dev/pulmu-app.mjs --runtime build/pulmu-process --trace build/trace/pulmu.json --image build/graphics/helltaker/UnityPlayer.dll --image build/graphics/helltaker/MonoBleedingEdge/EmbedRuntime/mono-2.0-bdwgc.dll --out build/local-app --pages 64 --cache build/local-app-cache
```

The output is a new runtime directory. **Keep it and the cache private.**
The pack contains executable bytes from the files you supplied. No image
is added to a normal build. Supply multiple `--trace` or `--image` arguments
to merge training runs or libraries. Use `--only` to disable the built-in
pack routes for the comparison. Choose `aot` or `full` in the launch driver.

The page budget applies across images. Each page can have up to `--roots`
observed offsets (default 64). Retired instructions and the cost of frequent
transfers determine priority. The first `--primary` pages (default 8) go in
the initial pack, with the rest loaded in chunks. Compare `--passes none`,
`default` and `compact` to measure the cost of additional Binaryen passes.
The cache key includes the compiler, settings, ABI, fetch bytes and offsets.
Every body, including cache hits, is checked against the interpreter at a
different image base. The live loader verifies the whole fetch window after
relocations. A changed window falls back to dynamic translation.

`pulmu-application.json` reports training coverage, missing roots, verified
blocks, incremental reuse, translation time and size. Measure actual
coverage separately on another traced launch using
`node dev/report-pulmu.mjs --coverage --trace build/replay/pulmu.json --runtime build/local-app`.
The report counts instructions attributed to actual pack bodies, excludes
host shortcuts and lists the hottest unserved entry RVAs. An entry can be
inlined into a dynamic module or skipped entirely on a different path.

## Differential tests

Run `pnpm test:pulmu:moonbit` from the repository root with MoonBit and
the project's normal Zig toolchain on PATH. Set `PULMU_FULL=1` to continue
through the final return in every program. The test loads self-contained
AMD64 PE fixtures at their image addresses and compares the Wasm and WasmGC
interpreters and their generated Memory64 code with a separate kwemu test
instance at instruction boundaries.
It checks registers, flags, XMM, the stack and writable data. The standalone
interpreter modules have no host imports.

These tests cover the CPU at the entry point. The fixture loader supplies
a writable mapping and a zero return address in place of Windows startup.

## Generated code

`moon build bridge --target wasm-gc --release` builds the compiler. The
same bridge can be built for `wasm`. Pass the resulting WebAssembly.Module
to [Compiler](runtime/compiler.mjs) or [FlatCpu](runtime/flat.mjs). The
compiler takes a snapshot of the instructions. Call `load` again to replace
it, even when new bytes are mapped at the same address.

Generated modules import `env.memory`, a shared Memory64. Floating-point
regions also import `env.fp` and `env.fpMeta` from `compiler.arithmetic`.
These call the same MoonBit implementation as the interpreter directly
from Wasm. For an adjacent SSE binary32 result and status pair, a
complemented descriptor requests the status in the upper 32 bits of
the result. For scalar SSE and packed binary64 arithmetic the emitter
uses Wasm directly when precision is masked and sticky, rounding is to
nearest and the data cannot raise another exception. Binary64 fallback
and x87 keep the separate metadata call. Supply a
separate compiler instance to each execution worker.
Paged regions additionally import `env.page`. The memory's
maximum comes from the memory descriptor supplied by the caller. Paged
entries use `f(frame, origin, epoch, argument, budget) -> retired`.
These are five i64 arguments and one i64 result. Origin relocates the
code, epoch identifies the validated snapshot, and the entry argument
is private to the selected body. A plain entry accepts zero. The same
type in flat mode takes data offset and size in place of epoch and
argument. Only committed instructions count. The frame holds the slots
from [the IR](ir/step.mbt), then a stop reason, a fault address, a lock pointer and a stripe mask.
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
the `LOCK` slot in [the frame layout](runtime/flat.mjs). Omit it only for
single-owner data. The flat reference interpreter uses private storage.

The WasmGC compiler can also connect the interpreter directly to Memory64.
Pass `{tier: 0}` to `PagedCpu` for interpretation alone. This mode ignores
JIT thresholds and shared code offers. Use `{tier: 0, reference: true}`
to compare the interpreter against single-instruction IR execution.

Win64 uses the same interpreter during JIT warmup and standalone execution.
The first visit decodes instructions on demand. Later visits can reuse
decoded operands and prepare a sequence up to a branch or page boundary.
Short instruction encodings can share a decoded operand across PCs. The
cache compares all four prefix bytes and keeps relative targets unresolved.
Preparation reads only instructions already cached in the current code
snapshot. Each entry keeps its own visit count, even for overlapping code.
Overlapping sequences recycle storage once their total length exceeds
one instruction per byte of code. Decoded instructions and counters survive
this eviction.
Standalone counters stop growing once the entry qualifies for preparation.
Short slices still stop at individual instruction boundaries. Faults
leave the PC at the unretired instruction. A store through an executable
alias stops the sequence before the next instruction. Dropping an image
also drops its prepared sequences.

The [prepared interpreter](interpreter/prepared.mbt) records addressing
modes, register slots and terminal branches. It skips flag calculations
only when a later operation replaces them before any use or possible
fault. Contiguous stack and register transfers can share a single lock
on an ordinary versioned page. If the entire span cannot be validated,
the CPU resumes at the first transfer and checks each instruction.
Scalar SSE and packed binary32 arithmetic use guarded Wasm operations.
The regular evaluator handles uncertain rounding and observable exceptions.
For a packed memory source the interpreter checks alignment and reads
the vector into two private slots. Both paths consume this same snapshot,
including when a single lane requires precise arithmetic. An unmasked
exception leaves the destination and MXCSR untouched.

The [VEX decoder](x86/vex.mbt) handles packed integer arithmetic and
logic, packed floating add, subtract, multiply, divide and square root,
vector moves, byte permutations, immediate shuffles, unpacking and the
two vector clear instructions. It leaves other extensions to the usual
unsupported-instruction exit. Guest feature reporting is unchanged.
The [lifter](ir/vex.mbt) uses two 128-bit operations for a 256-bit vector.
It checks the complete memory range before either half can commit and
tests the union of newly raised exceptions against the original MXCSR.
A VEX.128 register destination clears its upper half. Legacy SSE retains it.
The Wasm emitter keeps up to eight packed intermediates in vector locals
and extracts individual words on demand. Signed dword to double conversion
is exact and requires no floating-point status calls.

For a [loop on a single data page](interpreter/loop.mbt), Tier 0 can use
one translation and lock for several visits. Every memory operand must
have a fixed displacement from the same unchanged register. Before each
batch the interpreter checks both ends of the span, all required access
bits and the current mapping. It excludes executable aliases, explicit
barriers and instructions that could call the page service. The ordinary
and checked accesses use the same instruction logic, specialized when
building the bridge. The loop releases the lock on exit and periodically
on back edges, within the same publication interval as Tier 1.

For a register-only countdown loop with independent additions, the
[loop analysis](interpreter/induction.mbt) can sum complete iterations up
to the next budget or promotion boundary. The last iteration executes
normally to produce the final flags. Benchmarks of such loops measure
this shortcut, so include memory, branches and application workloads
when comparing dispatch costs.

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
The same threshold delays the first invocation of a
large precompiled DLL page (16 or more entries), since Wasm engines can
compile the entire page on that call. Promotion links all its entries
at once. Small modules and upgrades to running code still link eagerly.

### Asynchronous Tier 1

In a browser, the CPU snapshots the hot entry offsets, repeated local
destinations and the last two observed targets of each local indirect
branch. The [broker](../lib/process/pulmu-baseline.js) sends the immutable
fetch window and these hints to the [compiler pool](../lib/pulmu/scheduler.js).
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

The cost estimate for Tier 2 promotion uses the original compilation
time even when several CPUs share one physical job. Queue and delivery
time are tracked separately. The default estimate assumes an additional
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
The [history](../lib/process/pulmu-history.js) groups observations by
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
continue without IndexedDB. The [page cache](../lib/process/pulmu-page-cache.js)
retains up to 1,024 modules (256 KiB each) and 2,048 page histories. It
evicts older records in batches. A Tier 1-only benchmark bypasses this
learning path.

### Parking idle workers

In the standalone Windows adapter a long wait can outlive the browser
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

A small Wasm module provides typed functions for mapping,
loading, storing and acquiring the same memory locks used by the JIT.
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
Different indexed streams and loops with stack stores keep the usual
fallback when a register-specific bank is unavailable.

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

Each page caches decoded instructions. The committed frame, pending
faults and retired count are preserved across transitions. A worker
can enter validated links directly from process Wasm on the next CPU
invocation. A frame change, pending upgrade or promotion returns to the
dispatcher. A partial chain passes back its exact count and original
epoch, including when the first memory guard fails. Consecutive compiled
hits stay in a typed loop that checks each target PC and its code or
mapping generation. A miss returns to the mixed dispatcher. Explicit tracing
uses the instrumented dispatcher for every invocation. With
`follow: "observed"`, the baseline can return to the interpreter on an
already visited page and resume compiled code in the same chain. This
requires a retained snapshot for the current generation. First visits
and new compilation requests still go through the page dispatcher.
With a direct epoch word, consecutive interpreted pages can share the
register array. The adapter checks the epoch at every transition. A
fault, a compiled successor or a dispatcher exit commits the frame.
The interpreter can keep a clean copy of a register bank across compiled
calls in that chain. Each live JIT body records banks that its common
exit leaves untouched in the optional one-byte `pulmu:keep` section.
The dispatcher intersects these masks across all intervening functions.
The contract expires on a return to the host, a frame switch or any
module without that section. The `--timings` report counts slots read
and written separately from the slots still available on reentry.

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
module uses absolute addresses and stays private to this worker. Larger
functions continue through the link cache to avoid inflating the dispatch
table and the number of live registers.
The baseline can link observed indirect targets and fuse a recurring
round trip across two pages. The latter module
stays local to its worker. It checks the generation on page transitions
and revalidates both executable snapshots, including any instruction
suffix on the following page, after a mapping change. On targets
without typed function references the runtime uses the selected JIT tier
immediately.

## Paged execution

[PagedCpu and PageSpace](runtime/paged.mjs) can execute directly from a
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
scalar and XMM helpers on versioned pages except for the sole-thread
hits described above. Split operands still check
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
reads and scan lengths. The [budget contracts](cpu/bounds/charge.mbt)
also check how many complete blocks fit before a slice or promotion
boundary, and how many countdown iterations may be skipped while
reserving the last flag update. The arithmetic performed by each
instruction, loop recognition, decoding and code generation require
separate validation.

No solver, proof harness or verification pass runs in a guest or as part of
a regular build.
