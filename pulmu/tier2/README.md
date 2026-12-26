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

**Handoff.** A promotion needs eligible observations and enough expected
work to justify its cost. The dispatcher [samples the result](promotion/trial.mbt).
A slower path or a failed guard can return execution to the baseline.
[Tier 3](../tier3/README.md) is an independent build step. There is no
runtime promotion from Tier 2 to Tier 3.
