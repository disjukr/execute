# Execute's kwemu patches

The `vendor/unkernel` submodule pins [pithings/unkernel](https://github.com/pithings/unkernel)
at [x86-exp revision `81da182`](https://github.com/pithings/unkernel/commit/81da182fb05da2259df2f1fc886f75b24cbddd40)
from [PR #410](https://github.com/pithings/unkernel/pull/410) (kwemu ABI 10).
Initialize it alongside Wine.

```sh
git submodule update --init vendor/unkernel vendor/wine
```

`lib/build.js` exports only the needed kwemu files from the pinned Git tree
into a temporary directory, applies `patches/*.patch` in filename order, and
uses this directory's Zig build recipe. No Linux guest is built, and neither
submodule is modified. Zig 0.16, Git and tar are required for this build.

Patch numbers stay stable when patches retire. Upstream now covers the
mixed-mode RIP regression from `0001`. Far transfers return to the
dispatcher before changing CS and Execute's shared regions only combine
blocks of the same mode, so the ordinary upstream PC writer suffices.
Upstream also reuses deferred carry for INC/DEC (`0020`) and ADC/SBB,
and skips packed exactness checks when MXCSR precision is sticky (`0021`).

- `0002` holds Execute's browser runtime changes: the shared x86-64 decode
  cache, process-wide block JIT and runtime bridge. C callers define
  `KW_SHARED_X64_DECODE`. Each CPU keeps scratch space for decode and code
  emission. The cache announces pages using kwemu’s shared page tracking
  and rechecks newly published decodes before reuse.
- `0003` compares consecutive x64 block bytes in words, with byte checks for
  the tail and no reads beyond the decoded page.
- `0004` adapts the four-way cache and heat-based eviction from upstream
  [b6e533c](https://github.com/pithings/unkernel/commit/b6e533c1d4991af539b5d078e3666c627ac8a304)
  to Execute’s shared x64 table. Victim selection excludes blocks in use
  and ages only idle counting blocks.
- `0005` keeps execution translations across code epochs in shared mode.
  Every block entry checks the live mapping and instruction bytes, including
  JIT entries. Remote code writes still force an exit. Upstream maintains
  page references and synchronizes the write TLB.
- `0006` connects the shared blocks to upstream's SIMD emitter and scalar
  helpers. JIT modules import their worker's memory64 function table.
  During both emission and helper execution the caller holds a reader
  reference to the shared block, including its original instruction bytes.
- `0007` stores decoded generic operands in the unused tail of a shared
  block. Full blocks continue to unpack the remaining instructions in
  place. This adds no per-CPU memory and keeps byte validation unchanged.
- `0008` retains a small set of shared block reader references during a
  single emulator run. A hit still checks the live execution mapping, ISA,
  code-page tracking and original bytes. References are released on
  replacement and at every return to the host.
- `0009` checks the tail of each decoded block with an overlapping word
  ending at the last instruction byte. Short blocks use narrower loads,
  including when the block ends on an executable page boundary.
- `0010` fits long blocks of inlined x87 operations into the existing
  1 MiB shared CPU allocation. The fixed output buffer is 128 KiB in this
  mode. An overflow would otherwise leave the entire block interpreted.
- `0011` compares the signs of ordinary x87 operands when testing for
  equality, except for signed zero. Both FCOM and FCOMI use this logic.
- `0012` routes near `RET imm16` through kwemu's decoded and compiled
  return operation. PE32 stdcall functions can pop arguments without a
  generic helper. The stack adjustment follows a successful target check.
- `0013` connects hot x86 and x64 branches to upstream's region emitter.
  The browser can compile up to six blocks already pinned on one virtual
  and physical page in the same execution mode. Each subsequent block
  must be safe to evict after compilation. Its first use compares the
  live bytes with the original instructions. A miss returns to the
  dispatcher at the exact guest PC.
  The region checks interrupts, code epochs and the instruction budget
  on each transfer. Loops keep their own entry modules and can also
  be reached by a branch inside a region. Other pages use the usual
  dispatcher.
- `0014` updates a CPU's live, published code-page mark with one lookup
  when the shared decoder reuses it. Empty or evicted marks still use
  the original write-TLB and publication paths. Code bytes are checked
  on every block entry.
- `0015` includes x87 operands in kwemu's memory-range checks for shared
  blocks. It reads displacements from the pinned instruction bytes, keeps
  segment and page checks, and records the precise data pointer in the
  x87 environment even when several operands share a translation.
- `0016` keeps short PE32 x87 expressions in Wasm locals through the final
  store or comparison. A sequence can use up to eight registers, including
  live inputs that are exact normal binary32 numbers or signed zeros.
  The shared JIT checks the physical stack, exception masks and every
  memory operand. Arithmetic uses binary32 only with
  24-bit precision, nearest rounding and the precision flag already set.
  Special inputs, exponent boundaries and failed guards replay from the
  first instruction. Popped registers and the last memory address remain
  visible through FXSAVE and FNSTENV.
- `0017` packs 16,384 blocks into 1,024 shared sets. Each set has 16
  disjoint slices sized from 12 slots to a full decode. A short block
  may use any slice that fits. Each worker sizes its function table and
  generation arrays from the same block count. The process still starts
  with 16 MiB of Wasm memory.
- `0018` ends a normal scheduling quantum at the last whole block that
  fits, charging only retired instructions. This avoids decoding a new
  suffix for every instruction at the end of a slice. Small initial
  budgets still step individual instructions to guarantee progress.
- `0019` lets a PE32 region follow hot direct branches across up to three
  code pages. The root still uses its normal lookup. A first hop onto
  another page checks the executing CPU's live execute translation,
  physical page and published code mark before reading the instruction
  bytes. A miss returns to lookup at the branch target. The compiled
  path cannot fill a missing translation or change a page mark.
- `0022` keeps up to 512 decoded entries pinned for the duration of a run
  and caches the first-page byte count in each shared entry. Mapping,
  permissions, code marks and the exact instruction bytes are still checked
  on every lookup. The cross-page instruction checks its own second page.
- `0023` reuses the checked x87 state for adjacent expressions that
  restore the stack with a final binary32 store. An expression that
  needs more slots or single-precision arithmetic still checks the
  additional conditions. Each store and the popped registers remain
  visible if a later expression needs the scalar fallback.
- `0024` keeps popped x87 values in unused Wasm locals when the next
  expression overwrites them. Every guard in the next expression can
  restore those values and the previous instruction and data pointers
  before resuming in the interpreter. Guest stores stay in order. Full
  stacks and register-only comparisons still write the complete state.
- `0025` also recognizes short arithmetic expressions with live input
  registers and tests against zero. Arithmetic still needs the guarded
  precision and rounding mode and exact binary32 inputs. Popping ST(0)
  into itself preserves its old bits without copying them back.
- `0026` checks the binary32 exponent range with a single unsigned test
  on the common path. A zero product still checks the inputs before
  treating it as exact, preserving exceptions on underflow.
- `0027` remembers a recent PE32 indirect call, jump or return target when
  choosing hot blocks to compile together. A different target leaves the
  region unless its full address matches another checked member. Retiring
  a slot clears the hint on reuse. Register and memory calls include all
  possible back edges in the memory-check analysis.
- `0028` tracks the occupied entries in the per-run decode cache with a
  bitmap. This keeps more blocks pinned across a dispatch loop without
  clearing or walking every pointer on short runs. Only occupied entries
  can be read and every reader is released before returning to the host.
- `0029` uses two normalized 32-bit quotient digits for x87 division.
  For square roots, a binary64 estimate of the upper half is corrected
  using integer comparisons before computing the lower half. Both paths
  keep the exact remainder for all precision controls and rounding modes.
- `0030` includes FDIV, FDIVR and FSQRT in guarded PE32 single-precision
  groups. A final store or comparison replaces C1. A zero divisor, an
  invalid root or loss to zero returns to the extended path before any
  guest-visible change.
- `0031` folds signed 32-bit FILD and register FST/FSTP into these groups.
  Larger integers outside the consecutive binary32 range and empty
  register destinations take the scalar path. All tag and TOP changes
  remain local until the final store or comparison.
- `0032` checks the discarded significand bits before rounding x87 stores.
  Exact stores need no rounding-mode lookup. Inexact stores still check
  exponent carry and update PE and C1 before writing the operand.
- `0033` computes C1 for standalone x87 binary32 operations, including when
  the next instruction reads the status word. Products are exact in
  binary64. For sums the emitter compares the residual after subtracting
  the larger term, including when the smaller input would disappear in
  a binary64 sum. Unmasked, wide or exceptional cases retain the fallback.
- `0034` includes double loads and stores in PE32 single-precision groups.
  Every double load must survive a bit-exact round trip through binary32
  before the group can proceed. Exact widening preserves negative zero.
- `0035` emits masked FIST, FISTP and FISTTP directly for ordinary values.
  The 64-bit significand yields both the integer and discarded fraction.
  Range boundaries, special encodings and exceptions retain the reference
  path before any change to the stack or destination.
- `0036` borrows a hot block from the shared table during region emission
  when a service call or pin collision displaced its run reference. The
  compiler needs an existing execute translation and published mark. It
  skips contended sets and releases all borrowed references on return.
  Each emitted entry still checks the live mapping and instruction bytes.
- `0037` retires a single-byte INT3 block after the usual live-code, budget,
  and execute permission checks. It uses the same instruction entry and
  breakpoint logic as the decoder and skips a redundant JIT handback.
- `0038` checks the flat PE32 segments and alignment mode at region entry
  when no instruction inside can change them. A miss hands back at the
  first instruction with the full budget. Other segments, address and
  page checks, and regions with general helpers keep their usual guards.
- `0039` reports section PTE fills before an interpreter or JIT access.
  The host retains a shared section lease for the rest of the CPU slice
  and drops its section translations before releasing the lease.
- `0040` follows hot direct and observed indirect branches across AMD64
  code pages. Targets keep their full address and execution mode. Every
  first hop to another page checks the execute translation, published
  code mark and live bytes, just as in the PE32 path.
- `0041` predicts which way to check first after a run releases its
  block references. Lookups still hold the set lock and validate every
  hit. The dispatcher reuses the result of the shared heat update when
  deciding whether to try a compiled block.
- `0042` checks long instruction spans 16 bytes at a time with Wasm
  SIMD. The last comparison ends at the last decoded byte, including
  for unaligned blocks ending at a page boundary.
- `0043` lets the process worker try a registered AMD64 function before
  block lookup. kwemu translates the entry PC for execution, publishes
  the full code span and accounts for the retired instructions. A trace
  can probe other pages only when their execute translations and code
  marks are already live. The probe never faults in a predicted page.
  The function compiler and worker map live outside the patched sources.
- `0044` recognizes registered Win64 service thunks in the embedded PE
  images. Both the MOVABS/JMP and its private INT3/RET must still match
  their live executable bytes. kwemu charges the three instructions and
  releases the CPU before Wine runs. The following RET can use a warm,
  aligned stack read after the worker checks for mapping changes. A failed
  check leaves the instruction for the ordinary dispatcher.

The upstream x87 emitter and scalar fallback now replace Execute's
cached x87 address, transfer, arithmetic and register helpers. The shared
backend uses kwemu's SSE, AVX, MMX and integer emitters as well.

To update, advance the submodule pin and rebase the numbered patches against
the new emulator sources. Drop hunks already in upstream, then run
`node lib/build.js build/windows-tests --with-tests` and
`node lib/tests/check.mjs build/windows-tests`. Run the Chromium desktop
suite as well for the worker JIT, including the WoW64 MMX, SSE and x87
arithmetic fixture and the AMD64 cross-thread code change test. Keep general
Execute build wiring outside the upstream patches.
