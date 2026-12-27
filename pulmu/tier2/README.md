# Tier 2 · Optimizing JIT

Tier 2 uses observed execution and Tier 1 analysis to reduce repeated
dispatch, state transfers and redundant memory checks.

**At build time**, the shared compiler includes [specialization](specialize/flow.mbt),
[integer paths](trace/path.mbt) and [record paths](trace/record_path.mbt).
They use the common [optimizer](../compiler/optimize/) and [Wasm backend](../compiler/backend/wasm/).

**At runtime**, the [page registry](../runtime/js/pages.mjs) combines
[baseline advice and transfer counts](promotion/profile.mjs). For a
repeated crossing between two compiled regions, [PagedCpu](../runtime/js/paged.mjs)
can also [price a smaller path](trace/demand.mjs). A worker compiles
the selected entries while the CPU continues on its installed code.

An experimental loop-only policy uses the same sampled Tier 1 crossings
without per-page promotion counters. The [call loop planner](trace/call_loop.mbt)
follows a PE32 caller, a callee and a nested leaf through the observed
block boundaries. If the second branch still lacks the target of a direct
call or its continuation, Tier 1 can keep joining the missing blocks.
A later crossing can nominate the expanded path. Only the callee's entry
changes. The [Wasm loop](../compiler/backend/wasm/call_loop.mbt)
checks the budget for the primary path at its header. A second branch
can stay in the same function if its blocks lead back to the caller.
It checks the budget for each block and for the remaining caller code.
Each return loads the actual address and checks it against the known
continuations. Side exits keep the committed CPU state and use existing
dispatch links.

Every incoming edge must agree on the stack displacement before the
loop can reuse a private stack translation. A missing lease restores
ordinary memory accesses and the flags needed by a faulting comparison.
The [x87 emitter](../compiler/backend/wasm/x87.mbt) can carry binary32
values and tag checks through a single incoming edge. It materializes
the full register images for exits and discards those assumptions at
joins and backedges.

**Handoff.** A promotion needs eligible observations and enough expected
work to justify its cost. The dispatcher [samples the result](promotion/trial.mbt).
A slower path or a failed guard can return execution to the baseline.
[Tier 3](../tier3/README.md) is an independent build step. There is no
runtime promotion from Tier 2 to Tier 3.
