# Tier 1 · Baseline JIT

Tier 1 translates frequently visited x86 blocks and their observed
continuations into Wasm.

**At build time**, the shared [compiler](../compiler/compiler.mbt) includes
[template matching](templates/templates.mbt), [region discovery](region/discovery.mbt)
and [reusable analysis](baseline/reuse.mbt). The build packages the
[compiler worker](../runtime/js/compiler-worker.js) with the runtime.

**At runtime**, [PagedCpu](../runtime/js/paged.mjs) combines Tier 0 heat
with the [cost estimate](baseline/demand.mjs). The [broker](baseline/broker.mjs)
shares requests and the [scheduler](../runtime/js/scheduler.mjs) dispatches
them to workers. A ready body can enter the common dispatcher after its
code window and mapping have been checked.

**Handoff.** Tier 1 records completed blocks and transfers for
[Tier 2](../tier2/README.md). It stays available while a promotion runs
and can be restored after a guard fails. Disabling automatic promotion
leaves the baseline workers and [DLL packs](../tier3/README.md) active.
