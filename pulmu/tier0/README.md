# Tier 0 · Wasm interpreter

Tier 0 executes i386 and AMD64 code from the first visit to a block.

**At build time**, [buildPulmuEngine](../runtime/dispatch/build.mjs) runs
[the generator](generator/main.mbt). It uses the shared IR lifter and
[handler emitter](emit/handler.mbt) to generate Wasm handlers. The build
links the decoder, interpreter, dispatcher and memory adapter into a single
execution module inside `process.wasm`.

**At runtime**, [runPage](../runtime/dispatch/dispatch.mbt) enters the
[decoder](decoder/decode.mbt) and [operand preparation](prepare/prepare.mbt)
on a miss. The [cache](cache/) holds handler IDs and operands. Repeated
visits execute those handlers directly. The runtime does no IR lifting
for interpreted instructions.

Prepared instructions occupy three 64-bit words each. The inner loop
advances a byte pointer through this stream. A grouped transfer or a
fused zero branch advances it past each additional instruction it
retires. When a batch repeats, execution resumes after its four-word
header. The byte pointer stays local to the dispatch loop.

**Handoff.** A matching installed body can take over at a block boundary.
Heat and estimated cost drive [baseline compilation](../tier1/README.md).
While a worker compiles, Tier 0 can keep executing. Faults and budget stops
return the committed frame to the caller. The [reference interpreter](../reference/interpreter/)
runs only in tests.

### Prepared i386 operands

For an ordinary 32-bit memory operand, preparation records the register
numbers, scale and displacement. The high half of the displacement word
points to a segment slot in the frame. The [generated loop](../compiler/backend/wasm/tier0.mbt)
adds base, scaled index and displacement modulo 2³², then adds the live
full-width segment base. This works even when a second thread reuses the
record with a different FS. LEA skips the segment addition. Absolute
accumulator moves use the decoded address width. A memory PUSH or CALL
reads its source using the old ESP, which matters when it aliases the
destination. CALL checks the target before changing the stack.

A dword transfer or a binary64 x87 load or store can use the private
page index under the exclusive mapping lease. The loop checks the
lease, all high address bits and the last byte on every operation.
A service call can revoke the lease at any time between operations.
Other accesses use the regular memory adapter. Full tracing disables
the shortcut so that it can observe every access.

[Dword updates](../compiler/backend/wasm/tier0_alu.mbt) without a LOCK
prefix share the register ALU and flag calculations. Before the first
load, a single-page memory destination needs the private index or a
read/write tag and the physical page's stripe.
Splits, watched writes and other misses retry through the checked
handler before any flag or byte changes.
A following JZ or JNZ still consumes its own instruction budget.

The [floating-point controls](../compiler/backend/wasm/tier0_x87.mbt)
check pending x87 exceptions before FWAIT or FLDCW. Reloading FCW
can unmask a pending exception for the next waiting instruction.
FNSTCW, FNSTSW and MXCSR transfers do not wait. LDMXCSR checks for
reserved bits after the read, before replacing the old value. These
instructions preserve the last x87 instruction and operand pointers.

[Prepared x87 transfers](../compiler/backend/wasm/tier0_x87.mbt)
load normal binary32 and binary64 numbers and both signed zeros.
FILD m32int takes the exact signed dword through binary64, even under
24-bit precision control. Stores round directly from the 64-bit
significand using the current rounding mode. The discarded bits
determine PE and C1, including ties and carries into the next exponent.
An inexact conversion at the largest exponent or with unmasked
precision retries in the original handler. A failed memory access
publishes neither the new flags nor a pop.

FIST, FISTP and FISTTP use the same rounded magnitude for 16-, 32-
and 64-bit integer destinations. FISTTP overrides the rounding mode
locally. The tape checks the signed range after rounding, including
the extra unit of magnitude at the negative endpoint. An overflow,
empty cell or unsupported encoding retries before touching memory.

[Arithmetic and comparisons](../compiler/backend/wasm/tier0_arithmetic.mbt)
can read a resident binary32 or binary64 under a live lease or a
stable generation. In 24-bit mode a binary64 operand may carry extra
fraction bits. Keep them through the calculation and use a rounded
binary64 result only when it lies strictly between a binary32 number
and the next rounding midpoint. This determines the final value, PE
and C1 without relying on double rounding at a tie.
For 53-bit precision the same binary64 residual as the JIT supplies PE
and C1 for each instruction. At 64-bit precision only exact binary64
results pass. Failed checks leave both the stack and flags untouched.

[Register-only x87 operations](../compiler/backend/wasm/tier0_registers.mbt)
copy both halves of every 80-bit value, even for an unsupported encoding.
The frame stores cells in logical order while tags refer to physical
registers. A store or exchange reclassifies its result from the bits.
A stack or waiting fault goes back to the original handler before the
first write. FNSTSW AX reads just the status and does not wait.

Three operations amortize memory checks while keeping instruction boundaries.

* [Consecutive transfers](prepare/batch.mbt) can move up to 16 adjacent
  dwords between one ordinary cached page and the general registers.
  The loop checks the remaining budget before calling the adapter.
  A private page index hit works even when data and stack addresses
  compete for the same translation tag.
  On shared mappings the adapter stages loads and verifies the
  generation before publishing, or holds the stripe during the transfer.
  A changed address base, a segment change, or an explicit PUSH ESP or
  POP ESP ends the group.
  A wrapped offset can cross 2³² even inside an unaligned segment.
  On wrap, a short budget, or a failed page check the first instruction
  runs on its own. RET still reads and checks its target separately.
* A [repeating block](../compiler/backend/wasm/tier0_loop.mbt) can keep
  the first page translation and lock across a bounded number of trips.
  The initial range only predicts a useful page. Each access computes
  the current effective address, including any index changed by an
  earlier instruction. Leaving the page releases the stripe before the
  ordinary memory path takes over.
* [REP MOVS and STOS](../compiler/backend/wasm/tier0_string.mbt) with
  32-bit cursors can batch complete 1, 2 or 4-byte elements. A window
  ends at the earliest page boundary, publication interval, budget
  limit, or heat check. It uses the private index or probes the actual
  read and write tags before taking the physical locks in order.
  Overlapping copies follow the x86 direction, including virtual aliases.
  The original bound handler still runs on misses and during full tracing.
  It can reuse the plan for up to 32 steps without retaining a mapping.
  The shared decode cache carries only the element descriptor and the
  regular operands. Each CPU makes its own grouping decisions.

### Comparing two engines

From the repository root, supply two process builds or Pulmu Wasm images.

```sh
node dev/bench-pe32.mjs --before build/old --after build/new --tier0 --synthetic --cuts --mode exclusive
```

Repeat with `--mode shared` and `--mode checked` to separate use of a
private mapping from shared or fully checked memory. Each engine warms
its own prepared records. An independent execution trace records the
first pass under `cold`, warms up just like the timed CPU, then reports
`counters` for a single further pass. This keeps first-use handler calls
separate from the cost after links and leases become available.
A single retired instruction can involve
both inline work and a handler attempt. The JIT-only options `--slots`
and `--split-repair` are incompatible with `--tier0`.
