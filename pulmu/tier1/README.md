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

A worker can restore [an immutable instruction range](../compiler/ir/image.mbt)
and its [block inputs and grouping](baseline/reuse.mbt). Entry points and
branch observations belong to the current request. Changing an instruction,
its fetch suffix or its execution mode invalidates the affected range.
The broker merges compatible requests and checks the returned entry set.
The scheduler ranks jobs by age, class and the best estimate of remaining
work among their subscribers. It uses aggregate guest CPU time to limit
parallel compilation.
It keeps the first compiler alive. Extra workers expire after five idle
seconds, or twenty after they have received eight or more jobs.

**Handoff.** Tier 1 records completed blocks and transfers for
[Tier 2](../tier2/README.md). It stays available while a promotion runs
and can be restored after a guard fails. Disabling automatic promotion
leaves the baseline workers and [DLL packs](../tier3/README.md) active.
