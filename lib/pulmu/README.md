# 풀무 (Pulmu)

Pulmu is Execute's experimental AMD64 function compiler. It turns selected
guest instructions into WebAssembly that runs directly against the same
register file and mapped memory as kwemu. AMD64 launches use background
compilation, [launch profiles](#launch-profiles) and build-time translations
of selected [embedded DLL calls](#embedded-win64-calls) by default.

Pulmu's compiler, runtime support, tools and tests are [MIT-licensed](../../LICENSE).
The distributed `pulmu.wasm` also contains kwemu's GPL-2.0-or-later x86 decoder.
The combined binary is distributed under GPL-2.0-or-later.

Use `pnpm dev:godot` or `pnpm dev:chrome --offline` for an interactive run.
To skip the compiler worker and profile access for a comparison, pass
`--no-pulmu` to a Windows launcher or set the desktop prop to false.
Both options keep the bundled DLL optimizations.

```tsx
<ExecuteDesktop {...props} pulmu={false} />
```

See the [Windows launcher notes](../../dev/README.md#experimental-amd64-function-compilation)
for setup and tracing. The guest never has to wait for a compiler job.

## How an address reaches the CPU

1. With `pulmu` enabled the server starts a [compiler pool](scheduler.js) and reads a launch
   profile. [Startup compilation](startup.js) uses the main executable's
   file-backed code at its entry point and previously hot relative
   addresses while the process worker initializes. On PE load the
   [client](client.js) snapshots the mapped bytes under its mapping lease.
   A startup module is usable only if its full span fits the live range
   and every byte matches. A relocation or a shorter range causes a fresh
   compilation from mapped bytes. The compiler never sees process memory.
2. During execution the [broker](broker.js) also sees kwemu's shared JIT
   publications and subscriptions. For each hot PC, the client searches
   the sorted AMD64 runtime function entries in the PE exception directory.
   It can request both a function entry and a hot interior address. Leaf
   functions with no unwind data still work.
3. The compiler decodes reachable paths starting at each candidate. It
   respects known function boundaries. A 4 KiB snapshot can span two
   executable pages, even when the boundary splits an instruction.
   The worker reads each mapping separately. Dispatch marks the entry
   page. A generated probe checks for a live execute translation and
   published code marks on the second page before touching guest state.
   At dispatch a live execute TLB hit lets the CPU mark the full
   continuation, including chunks reached only by untaken branches.
   This never walks a page table speculatively. An in-flight translation
   can only test existing marks.
   A cold mapping goes back to kwemu. A changed byte on either page
   retires the translation. A branch to another page is a side exit
   unless the second page is also reached by contiguous decoding.
   This keeps a cold error path from disabling a hot loop.
   At an interior address a direct branch can reach earlier instructions
   in the same function. The guarded span starts at the first reachable
   byte, which can precede the entry PC. Larger functions can execute in
   pieces. A call writes a real return address to the guest stack and
   exits at the callee. A return reads the live guest stack.
4. The broker shares each resulting `WebAssembly.Module` among interested
   threads of that process. Workers install local function references
   between CPU slices. Unmapping an image releases its entries and rejects
   late jobs for the previous mapping.
5. The [kwemu dispatch hook](../kwemu/patches/0043-amd64-function-dispatch.patch)
   checks the worker's [entry table](../process/pulmu.h) before block
   lookup. An absent entry, unsupported instruction or failed guard uses
   the existing execution tiers. PE32 and WoW64 retain their regular path.
6. When an entry becomes hot, the worker can also request the observed
   successor in any live mapped image. This picks up short functions which
   may never cross the JIT threshold on their own. The worker samples
   consecutive transfers. Two laps with matching source PCs, targets
   and instruction counts can trigger [trace compilation](src/trace.zig).
   At a profitable call site a stable successor vote can also request
   another sample. Two matching calls with the same callee, counts and
   continuation can form an inlined path ending at the observed return.
   If that continuation leads back to the caller, its own control-flow
   graph can follow the pair in the same module. Different branches and
   lap lengths remain possible. The return and indirect back edge check
   the actual guest targets.
   Unloading a member image, changing its code or repeatedly failing to
   finish a lap releases that path separately from the ordinary translation.
   A short budget does not count against a path, and a fresh heat window
   can select another target without losing the original function.
   The worker snapshots each span under the mapping lease. The spans
   and their headers must fit together in the
   compiler's 4 KiB input. Full 64-bit PCs let a trace cross EXE and DLL
   mappings more than 4 GiB apart, follow calls and returns, and keep registers
   in Wasm locals across multiple laps.

## Embedded Win64 calls

The browser's shared JIT and Pulmu both use the same embedded DLL path.
The loader publishes only the linked RVAs of selected scalar, heap and
lock stubs from Execute's own images. The [worker table](../process/builtin-leaf.h)
is a hint. A collision, cold translation, changed target or changed byte
falls back to normal AMD64 execution. The table does not match by DLL
or function name at run time. Unloading an image removes its hints.

The private breakpoint still enters the same precompiled Wine/Wasm service.
After a verified call the worker can resume within the original scheduling
quantum, reacquiring a CPU and checking mapping changes. Waits and wakes
go through Wine. Guest callbacks keep their individual dispatch boundaries.
Simple last-error, status and PEB accessors use the guest's TEB directly,
so the caller can trace through them without a breakpoint.

The [build](precompile.js) also translates the linked Win64 UCRT exports
`strlen`, `wcslen`, `strcmp`, `wcscmp` and `memcmp` into Wasm. The server
worker carries the modules and their source bytes. It prepares them for
the loading thread when the DLL is mapped. Other threads subscribe through
the shared block JIT, including hot blocks inside a function. With
`pulmu={false}` these modules run without starting a compiler worker,
fetching `pulmu.wasm` or reading a profile.

The embedded Kernel32 and Ntdll TEB accessors are also in the server
worker. These seven small bodies wait for a hot block or profile hint.
If kwemu already serves an accessor inside a caller's region it can
stay there without installing a separate module. Multiple callers can
instead make the shared DLL entry itself hot.
The build checks them through RET with a separate two-page guest TEB
including the self pointer, last error, last status and PEB pointer.
The verifier compares both pages against kwemu after each sample.

The [offline compiler](package.js) also inspects every linked AMD64 DLL
and driver, including the four embedded images. [Entry discovery](images.js)
uses export ordinals and names, initializers, AMD64 runtime function
records and direct calls in translated code. Forwarders and data exports
have no body. A candidate is a possible starting address. Translation
can cover just a prefix up to a call, snapshot boundary or unsupported opcode.

Training can add an entry inside an existing unwind range. The observed
code must have reached the same heat threshold as a dynamic translation
and executed independently of an inlined path. Entries that require a
backward prefix stay dynamic. The profile records offsets from the start
of the enclosing function, counts and a digest of the DLL name, start RVA
and all file-backed bytes in the range. A new link timestamp is harmless.
A change to any instruction in the range invalidates its interior hints.
The compiler always decodes the final PE and keeps its ordinary guards.

The build deduplicates identical source and Wasm pairs. It runs local
[Binaryen passes](postprocess.js) in batches, preserves the per-function
ABI and keeps smaller results. The five inline CRT functions keep the original
lowering. Before packaging, the [verifier](verify.js) runs each result
in isolation against kwemu with three deterministic register and stack
states. An interior entry has two additional samples with valid pointers in
nonvolatile registers and different array indices. The verifier uses the
Wine spec's argument types when available, checks cold
probes and a changed source byte on each guarded page, and compares register state and memory after exactly
the reported number of instructions. If the first instruction cannot run
in any sample, a fresh interpreter locates its first page fault. For a
global, constant or import slot in a readable data section, the verifier
maps that page with the linked bytes, zero-filled tail and PE write
permission. It reruns the samples and compares the full extra page too.
These bytes only seed the offline tests. At runtime the module still
checks access and reads the live, relocated data. A mismatch fails the
build. These samples cannot prove correctness on every path. Entries
making no progress, single-instruction cases and service gates keep
their existing execution paths. The reference CPU never ships.

[Direct calls](link.js) at the end of a single block can include a
second function in the same image. A short straight-line pair shares
one SSA block when it fits within one interrupt poll interval. A longer
or branching callee keeps its control-flow graph and its polls. A nested
call or a side exit continues from the exact guest PC and stack state.
The build optimizes the pair and both individual functions, then tests
the pair with both executable ranges mapped, a cold callee and changed
bytes. It selects the pair only if a sample reaches the caller's return
address and the result is smaller than the two optimized bodies combined.
When the caller has an unwind record and the return site is on its page,
the build tries a second graph that includes the continuation. Every RET
checks the live stack slot. The same sample must first return in the pair
and then retire additional instructions in the extended graph. This body
must beat the combined size of the best pair and the optimized continuation.
The callee retains its standalone entry for other callers. Packed pairs use
the CPU's regular live pointer for the caller's entry page and guarded page
probes for its remaining bytes and the callee. A failed probe leaves the
original x86 PC untouched. Pack records distinguish linked calls from
standalone entries that also use a second page.
Run `pnpm bench:pulmu --dll branch --detail` to exercise Shlwapi's
`StrToIntExW` with decimal, hexadecimal and invalid strings. Both the
JIT and dynamic Pulmu runs use the linked offline code. Pass a runtime
from before a packaging change with `--baseline DIR` to isolate its effect.

The [standard profile](standard.json) uses Win64 library benchmarks,
Godot's 500,000-iteration GDScript loop, and the Chrome 159 local navigation
and restart test. It includes preferred pack entries, interior entries and
layout votes that survived verification. Use [`pnpm train:pulmu`](../../dev/README.md#experimental-amd64-function-compilation)
to pool the diagnostic runs and filter a candidate after rebuilding.
An interior entry or a selected layout automatically puts its body in the
first file even if the profile has no separate preference for that entry.
[Training](training.js) uses only the diagnostic launches
of the current runtime. Each thread votes for a path length in an unlinked
pack entry. A length must have more residual votes than half the total
number of calls across the recorded threads. The compiler matches the
DLL name, RVA and exact guarded bytes, then infers only unambiguous forward
edges. It keeps both arms and tests the resulting code against kwemu.
The profile contains no guest paths, load addresses or code bytes. Build-time ABI samples
can also suggest a layout for an untrained entry when most samples agree
and the optimized body does not grow. Both layouts must retire the same
number of instructions on each validation input.

To train on a particular workload and replace the standard profile for
one build, run these commands from the repository root.

```sh
pnpm bench:pulmu --dll math --aot-profile build/math-profile.json
node lib/build.js --with-tests --aot-profile build/math-profile.json build/math-runtime
```

The math test checks `floor` and `modf` including signed zero, subnormals,
infinities and values around 2⁵². It also checks both UCRT sign masks on
binary32 and binary64 inputs including negative NaNs. `copysign` and
`copysignf` must read masks from the live DLL and preserve payload bits.
The `--dll alloc` and `--godot` benchmarks
also accept `--aot-profile`. Changing a DLL never requires deleting a profile.

Use `pnpm dev:chrome --trace-pulmu` to inspect `window.pulmuFunctions()`
on the local test desktop. The automated Chrome runner also accepts
`--trace-pulmu` and saves per-thread statistics in `pulmu.json` and
the DLL-only training profile in `aot-profile.json` under `--out`.
The trace includes guest image names and addresses. Only the latter
file is an input to the offline compiler.

Build with `--with-tests` to inspect `tests/pulmu-libraries.json` in
the output directory. It lists each DLL, export and unwind counts, direct
edges, ABI sources, emitted sizes, maximum instructions exercised in a
sample and the final route at each RVA. Run `pnpm bench:pulmu --dll pack`
to check searches across page boundaries with and without dynamic compilation.

At runtime, an image mapping alone does not fetch a [pack](packs.js).
The manifest splits ranges wherever a known entry falls between packed
code spans. An uncovered service gate or thin accessor can therefore
run without fetching the table for its neighboring functions.
The first hot or profiled candidate in a range requests the group's
address table. The same file contains bodies observed in the training
workload, including linked bodies and trained interior entries. The
loader binary-searches the complete table by RVA. Only a matching record
outside this set requires its group's `-extra.bin`. Two addresses sharing
the same code and module use one copy even if only one was observed.
Serve all `pulmu-*.bin` assets as binary files. The supplemental files
contain independently compressed gzip members, with their offsets, lengths
and SHA-256 digests in the first file. The build starts a new member
after 128 KiB of decoded data at the next body boundary. The worker
requests each member as a byte range and verifies it before decompression. When the
server returns a full file, the worker checks that response once and
shares it across requests. Only requested members are decompressed and
only requested bodies are compiled by the browser. Missing files or a
mismatch leave the other execution paths available.

The loader must identify a bundled mapping and the worker must match its
entire code span before reusing a module. A changed or truncated span
stays on the ordinary CPU path. When dynamic compilation is enabled it
can also compile the live bytes. Each call still checks live code, page
permissions and the CPU budget.

## Compilation and correctness

[kw.zig](kw.zig) connects the compiler and test interpreter to the same
pinned kwemu decoder, CPU configuration and register layout. The runtime
compiler itself is written in Zig and emits Wasm binaries directly.

- [Decode](src/decode.zig) and [graph construction](src/graph.zig) follow
  direct control flow, including back edges. Unknown instructions end only
  the affected path. Calls and indirect branches terminate a region.
- [Control-flow layout](src/layout.zig) maps forward branches to Wasm
  blocks and single-entry cycles to nested loops. Crossed loops or jumps
  into a loop body use a dispatch table. Each join tracks the longest
  forward path since the last interrupt and epoch check. Back edges always
  poll. A batched loop starts with a fresh polling interval.
- [Lifting](src/lift.zig) builds [SSA expressions](src/ir.zig) with block
  arguments for the GPRs, six arithmetic flags and two lanes per XMM
  register. It supports integer arithmetic, multiply, shifts, rotates,
  byte reversal, stack operations, control flow and selected legacy
  SSE/SSE2 moves, sign masks and logic. Context capture can read segment
  selectors and MXCSR. PUSHF merges the current arithmetic flags with
  the remaining control bits. POP to memory uses the post-increment stack
  pointer for addressing and retains the old pointer on a failed write.
  Floating-point arithmetic, FXSAVE/FXRSTOR, traps and VEX still use kwemu.
- An ordered atomic node implements aligned memory XCHG and locked
  ADD, SUB, ADC, SBB, INC, DEC, AND, OR, XOR, NOT, XADD and CMPXCHG.
  The CPU supplies the same pair lock used by kwemu for overlapping
  aligned and unaligned operations. After checking write permission and
  alignment, a translation attempts acquisition once. A busy lock or
  unaligned operand resumes at the original instruction in kwemu. No
  calls, polls or side exits can intervene between acquisition and release.
  Each operation uses one Wasm atomic RMW and derives flags and register
  results from its returned value.
- Value numbering and constant folding share pure expressions. Backward
  liveness keeps needed values on the hot path, postpones exit-only flags
  and reconstructs guard-only values on a miss. Pure expressions with
  one consumer go directly on the Wasm operand stack. Ordered effects
  keep their position even when only a side exit needs the result.
  A block can reuse an address translation for the same permission and
  an equal or smaller access. Loads and stores remain ordered. A side exit can reuse the
  result of a load even if a later instruction overwrote its source.
- [String scans](src/scan.zig) recognize byte and word NUL tests, first
  and last character searches, paired string comparisons and bounded
  searches and comparisons. Each SIMD read needs a warm translation for
  the entire vector. Bounded scans also check the remaining count. A
  character search skips only lanes that cannot match or terminate the
  search. A counted memory search treats NUL as ordinary data. The
  last scalar iteration restores the exact registers, flags and PC.
  Short budgets and page ends keep the original loop.
- [Loop optimization](src/affine.zig) recognizes nonzero tests and ordered
  comparisons on single-block loops. It proves constant strides on
  both sides of a comparison. With wrap excluded, checking both ends of
  the skipped prefix suffices even for a moving bound. Unit steps toward
  zero use the exact distance to zero. The compiler composes affine updates
  or unrolls nonlinear work into one SSA block. Tier 2 and AOT also batch
  reads from an invariant, prechecked range when the trip test is
  independent of the data. Only the translation is shared. Every trip
  still issues its own loads in guest order. A final scalar iteration
  produces exact flags. Each batch respects the remaining instruction
  budget and kwemu's polling interval.
- The trace compiler decodes a candidate path through each span. Retired
  counts and targets can be ambiguous. It proves direct edges and checks
  conditional and indirect destinations before committing the transfer.
  A different callee or a changed return address exits at the original
  call or return. Stack writes and reads still use guest memory. Each lap
  polls at least once and long laps poll every 64 instructions.
- [Emission](src/emit.zig) produces a single memory64 function. Ordinary
  translations import only the process memory. Traces also import a
  nonfaulting probe for executable pages with live code marks. The
  generated code checks mode, flags, interrupts, code and
  code-marking epochs, and every source byte before entry. The CPU first
  validates execute permission and marks the covered code chunks.
  Changed bytes retire the translation. Memory operations require a
  matching kwemu TLB entry for the whole access. Split accesses, missing
  permissions, writes to marked pages and noncanonical addresses resume at
  the original instruction. Aligned 16-byte transfers use kwemu's sequence
  counters so a reader cannot accept a torn pair.
- The function returns its retired instruction count. A zero result changes
  no guest state. A stale-code result of `-1` disables the translation. Every
  other exit commits the exact RIP, registers and flags for the retired
  prefix. Previously completed stores are never replayed.
- If a translation repeatedly completes zero instructions with enough
  budget, subsequent visits go directly to kwemu. The first retry is
  immediate to allow for a cold TLB. Each further failure adds one
  skipped visit, up to 255 within one kwemu run. A new CPU slice retries
  on the first visit, since linked kwemu blocks may bypass the dispatcher
  for most of a slice. Success or replacement resets the per-PC,
  per-worker failure count. A skipped visit never bypasses kwemu's normal
  instruction or mapping checks. `pnpm bench:pulmu --guards` tests a
  split read followed by an aligned read at the same instruction.
- Traces belong to the observing CPU worker. It verifies the versions of
  all members at installation and all live bytes on every entry. A trace
  with no progress falls back to its original function, which can still
  run on a short budget or after another page changes.

## Scheduling and caches

The [scheduler](scheduler.js) owns a single compiled Pulmu engine per process
group. Each [worker](worker.js) instantiates it with a private arena. Live
requests and the executable entry take priority. The queue ages waiting
jobs, shares identical in-flight snapshots and drops obsolete requests.
The pool grows with demand and shrinks when idle. It samples the guest
workers' active time to leave room for execution. The first worker handles
profile updates even when the others are busy compiling.

Dynamic translation starts at Tier 1. The [CPU](../process/pulmu.h) starts
sampling a candidate after it earns its first hot launch hint. One in 127
eligible calls contributes a time sample. A slice with too little budget
for even the first block cannot contribute a time or guard observation.
Each window tracks calls, retired instructions, misses and a majority vote
for the successor and path length together. Observation windows double
after each evaluation.

[Block placement](src/placement.zig) uses the dominant exit and retired
length to recover a likely path through a forward control-flow graph.
Bounds on the remaining path length rule out competing successors.
The pass stops at an ambiguous choice or a join with unplaced predecessors.
It keeps both arms and all original fault PCs. The hint uses a relative
exit within the same image and just a length otherwise. Both values take
part in job identity, launch hints and persistent module validation.

The [promotion policy](client.js) estimates savings over one more window,
discounts guard failures and weighs the estimate against compilation and
installation costs. The fractions for scans, loops, memory checks and
control flow are heuristics. The scheduler runs accepted Tier 2 work at
low priority while Tier 1 stays callable. A failed optimization, an
unchanged result or an obsolete mapping cannot replace a working entry.
An upgrade can replace a trace's fallback without dropping the trace.
The new version has to run hot itself before
it can earn a Tier 2 launch preference and persistent Wasm entry. This
updates the original launch count only once.

When a hot span contains exactly one CALL and the return site is inside
the same span, the broker can request that continuation at low priority.
Such a short block may never reach the independent JIT threshold.
On first execution of a hot call site or its continuation the CPU can
also report the observed exit to prepare a missing callee. These jobs
do not follow further calls speculatively. Each destination must still
map to live executable code and earn its own heat before persistence.

An isolated indirect jump through memory or a register can forward
execution to a function. It collects a target vote during its first heat window.
When the target is stable and the estimated savings cover the cost, the
worker lowers the jump and the complete available destination CFG together.
If a hot caller led into this thunk, its observed path can form the first
block. A return to the same caller resumes directly in the graph. The
generated code checks the live jump operand, all source spans and any
predicted return before committing its stack adjustment. The ordinary
dispatch entries stay available on a miss. Use `pnpm bench:pulmu --dll thunk`
to exercise this path on variable-length calls into UCRT. A register
jump may be shared by many callers with different targets. A particular
call site can still earn its own guarded path after two matching samples
and a favorable cost estimate. `pnpm bench:pulmu --dispatch` tests two
separate callers sharing a jump that alternates destinations.
When a single jump changes target at the same point in a candidate
loop, the sampler can extend the period past the first repeated PC.
Every edge of this longer period must match on the next lap, including
the order of targets at the shared PC. The cache keeps that order and
the trace guards each occurrence independently. Use
`pnpm bench:pulmu --vary` to exercise two targets at one call site.

There are three dynamic caches.

- A guest thread owns its callable functions and dispatch slots.
- The group holds weak references to reusable modules. Different mappings
  must agree on the full guarded byte span before sharing a module.
  A cleanup callback releases the saved span when the module is collected,
  even if the guest never requests that address again.
- The optional `modules` store in the same-origin `execute-pulmu` IndexedDB
  database holds Wasm binaries for functions and traces that actually ran hot.
  [Cache verification](cache.js) covers the build, dispatch ABI, tier,
  image, RVA, metadata, live instructions and generated Wasm. A miss,
  incompatible build or unavailable storage leaves compilation enabled.
  The browser still compiles Wasm into host code on a disk hit. A trace
  uses an image index and RVA for each member. The worker supplies other
  images' current bases as immutable Wasm globals at instantiation. The
  digest covers their ordered keys, all member headers and guarded bytes,
  the trace kind and the predicted return RVA for an open path. The module
  checks live code and page permissions on entry. A direct branch that
  depends on the current distance between images can still compile in
  the observing session without entering this cache.

The first path to actually run hot at a site is its launch hint. A later
phase can use a different target without replacing the launch hint. The
cache keeps each ordered path separate, so the next observed switch can
reuse the second body after validating it against a fresh snapshot.

Generated Wasm contains bytes and constants from the guest program. Treat
this store as executable data on a trusted origin. Its checksum detects
corruption, and cannot protect against scripts controlling that origin.
Use `pulmu={false}` or `--no-pulmu` to skip both persistent stores. Clearing
site data removes the profiles and generated code.

## Launch profiles

The browser's same-origin `execute-pulmu` IndexedDB database holds an image
identifier, relative virtual addresses, preferred tiers and counts of hot
launches. A trace records an ordered list of RVAs and instruction counts,
the image key of each foreign member and the return RVA for an open call.
When a closed cycle visits the EXE and a DLL, it starts at a stable EXE
entry so different applications do not compete for a common DLL's profile.
Indirect jumps can include the caller that led into the jump. The broker
waits for all participating images in any load order and resolves each
address against its own current base. Ambiguous mappings stay local. The
identifier uses PE metadata and a sample of executable sections. It is
only a scheduling hint. The `functions` store contains no file paths,
machine code or generated modules. Reloading the same URL can start compilation earlier.
A new port has a different origin.

For Execute's own PE builds, LLD derives the COFF timestamp from the
linked image (`/Brepro`) unless a build supplies an explicit timestamp.
ICU omits the unshipped PDB, whose identifier can change with the build
directory. This allows identical rebuilds to reuse the same image keys.
Guest files keep their original headers. Key matches still require the
usual live byte, permission and compiler build checks.

A translation earns a profile entry after it actually retires the shared
JIT's heat threshold on a thread. Each process records a given live
translation once. An installed trace must independently reach the same
threshold before it can extend a profile. Fallback calls do not count.
On relaunch the loader's worker can compile the trace as soon as all
its members arrive. Every guard still runs. Each launch uses the currently
mapped bytes even if the image was rebased. Unavailable storage leaves hot
compilation enabled. An unavailable compiler leaves the existing CPU path running.

## Verification

```sh
pnpm --filter @disjukr/execute test:pulmu
pnpm bench:pulmu
pnpm bench:pulmu --godot
pnpm bench:pulmu --godot --iterations 2000000 --split
pnpm bench:pulmu --godot --detail
pnpm bench:pulmu --inline
pnpm bench:pulmu --dll link --detail
pnpm bench:pulmu --dll thunk --detail
```

The [differential harness](../tests/pulmu-harness.mjs) executes the generated
module and kwemu's reference interpreter from the same initial state. It
compares the register file and affected memory at the exact retirement
boundary. The browser suite also runs a real Win64 PE, checks profile
replay and changes live code between calls on several guest threads.

The [seeded decoder test](../tests/pulmu-fuzz.mjs) also feeds 4,096 byte
sequences to the compiler, with random registers and mapped pointers.
Its report distinguishes samples that produced a translation from samples
that retired guest instructions. Set `PULMU_FUZZ_CASES` for a longer run.
To reproduce a failure, use the reported `PULMU_FUZZ_SEED` and set
`PULMU_FUZZ_CASES=1` before running the test.

The same suite generates 256 functions combining integer and XMM updates,
conditional branches, overlapping memory accesses and cold translations.
Each function runs with four initial states, with budgets around the polling
boundary. Use `PULMU_MIXED_CASES` and `PULMU_MIXED_SEED` to extend or replay
this test. Another 256 cycles cross between executable pages with five
initial states each. Use `PULMU_CYCLE_CASES` and `PULMU_CYCLE_SEED` to
control these cases independently.

For diagnostics pass an `onPulmu` handler to `ExecuteDesktop`. Events report
successful compilation, persisted profile entries and per-thread counters.
Compilation metrics include queue wait, concurrent jobs, lookup time, IR
size, per-pass timings, emitted bytes and browser compilation time.
`pulmuJob` reports one pool job for the entire process group (`pid` 0).
Shared subscribers and in-memory hits add no work. The worker reports
time in translation and native compilation, excluding queue and disk
waits. A restored module counts only its native compilation time. Jobs
cancelled before starting cost zero. An abandoned job lost its last
subscriber during compilation. Time is unavailable if the worker dies.
`window.pulmuStats().pool` sums these outcomes separately from the
metrics attached to published modules. The two sets overlap. Forecasts
refer to published promotions and cover one more observation window.
Use untraced launches to evaluate end-to-end savings.
Per-thread `cpuMs` includes `pulmuMs`. The latter measures entry attempts
including misses. `serviceMs` measures DLL dispatch excluding reentrant CPU
work. These timers pause during broker and mapping waits. `installMs` covers
creating and registering a local instance. Concurrent worker times overlap.
Tracing itself has a cost, especially on workloads with many short calls.
On a `pulmuCompiled` event, `span` counts the guarded bytes beginning at
`pc - BigInt(prefix)`. The optional `startup` field records whether a verified job
was already complete (`ready`) or still running (`pending`) when the
loader requested the mapped address. It is absent for ordinary translations.
`pulmuCycle` gives the entry PC, number of translations in the path,
compilation time and whether the path came from the launch profile
(`replay`). The `cycleRetired` and `inlinedRetired` fields of `pulmuStats`
count instructions in fixed cycles and inlined call paths respectively.
`precompiled` on a compilation event
indicates a module built from a bundled DLL. `precompiledRetired` counts
instructions executed directly in those modules, excluding dynamically
formed cycles. `packedRetired` is the subset from lazily loaded DLL packs.
`tier2Retired` counts direct execution of optimized dynamic entries.
An event with reason `promote` includes estimated costs and savings in
milliseconds. Use `pnpm bench:pulmu --hot` to exercise overlapping reads
and verify both live promotion and reuse on relaunch.
`builtinCalls` counts verified service
entries separately. Their instructions contribute to `charged`.
For an execution share, keep the latest counters for each `(group, pid, tid)` and
divide total `retired` by total `charged`. The denominator includes kwemu's
charges for repeated string operations. This is a measure of CPU coverage.
Measure elapsed time separately with tracing disabled.

Use `--detail` to rank entries by worker time in the diagnostic launches.
The separate timed runs always disable tracing. With `onPulmu`, the
`entries` snapshots in `pulmuStats` give per-translation counts, including
the time and misses of a replaced tier. The worker reports them periodically
and at exit. Keep the latest detailed snapshot for each thread. The test
pages expose these rows as `window.pulmuFunctions()`. A `+call` label denotes
a call linked at build time. The `trace` column is the subset of instructions
retired by a dynamic cycle or call path. `longest` is the most instructions
retired in a single dispatch. The `--dll link` fixture checks SID field
addresses and last-error state through packaged KernelBase accessors.

While tracing, workers send only the counters that changed in a slice.
The broker keeps these by translation identity, even when two versions
ran at the same address. It flushes the last available breakdown on
process shutdown, including for peers terminated before their own exit
report. `window.pulmuThreads()` shows each thread's latest totals and
attribution. A false `final` marks the last reported slice of such a
peer. It excludes any work done after that slice.

During execution the broker sends a full breakdown about once per second
of CPU time per worker. The latest `pulmuStats()` totals can be several
slices ahead of `pulmuFunctions()`. Use `window.pulmuSnapshot()` when
comparing function and thread totals during a run. It pairs each worker's
rows with the counters from that worker's last detailed report. Workers
can report at different times. Compilation counters remain live. The
session and per-thread instance numbers distinguish launches, replaced
translations and multiple installations at the same address.
