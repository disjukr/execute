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

The experimental `paths` policy on i386 and AMD64 uses a stable
Tier 1 handoff and completed block counts. Its [path selector](trace/hot_path.mbt)
starts at the observed entry and follows reachable successors using
branch votes. A call can join the path if its frequency and likely
savings justify its size. With no inlined caller, a RET can follow a
selected label after four or more completed returns. Tier 1 cancels
pairs of different targets and requires the remaining votes for one
address to cover at least three quarters of the original visits.
It keeps the candidate and count in private Wasm globals. The worker gets
relative links between selected labels. Each return reads the guest stack
and checks the actual PC. A hot prefix can end at a committed
instruction before an unsupported step or an unpredictable branch.
A straight path can check the whole trip budget at entry. If the hot
edge leads back to an interior label, only the suffix repeats.
A less frequent arm may skip blocks and rejoin a later label on
the path. Both literal targets remain in the graph. A shortcut
cannot exceed the original budget, and only executed instructions
count toward retirement. Stack projections and register definitions
must account for both predecessors. A second arm leading back to
an earlier block cannot use this shortcut.

An open PE32 path can encounter a RET from a function whose caller
was outside the trace. When the remaining suffix has at least six
instructions and no earlier shortcut can bypass the RET, the callee
can run with just its own budget. On a matching return, the caller's
suffix checks the remaining allowance at its first block. A different
return address leaves immediately with the committed PC and ESP.

An automatic PE32 path can return into a caller that ends with an
indirect CALL at the same continuation. The private entry can run another
iteration only after that CALL has pushed its return address and the
computed PC matches the head. If the sampled path ends earlier at a
direct CALL, the compiler can check a short sequence of balanced direct
calls and returns within the same verified code pages. The public entry
and the measured path description stay unchanged. A complete path can
therefore retire more instructions than the measured prefix in one visit.

This optimization requires exclusive access, the low page index and a
code epoch. It validates the control flow and memory operands in program
order before committing each iteration. Dword loads can consume the most
recent store to the same physical address. Partial overlaps and missing
translations leave before publication. A first miss resumes the precise
path. A later miss returns to dispatch at the committed PC, since the
original stack projection could be stale. The ordinary shared and short
budget paths keep their original guards.

While preparing a private job the CPU can read observations from
up to two more Tier 1 bodies. A frequent observed handoff or a
return vote can nominate an owner. All selected pages enter the
same snapshot check. The worker decodes the original bytes and
the CPU rechecks the borrowed owners before installation. Only
the two original endpoints contribute to the crossing estimate.
A private entry can lend its retained Tier 1 observations to another
pair of live baselines. Every return still checks its current PC.
If the wider graph cannot close, the selector can keep a shorter
path through both endpoints. It may stop at an unconditional exit
from the original pair. The broker keys this boundary separately.
A deferred call loop keeps its seeds available for a later join.

A PE32 Tier 1 join can hide both a cross-page CALL and its RET from
the edge sampler. Under automatic selection, a possible direct callee
in such a join gets one review after about eight million instructions
at its public entry. The dispatcher uses its usual promotion balance
and leaves any unspent credit intact. A queued PC cannot spend a new
binding's balance. The CPU checks the current RET votes, continuation
and public owner before submitting the existing retained-call job.
The worker verifies the actual code. This job gets no credit for
eliminating a dispatch inside the joined body. Profiles record
`reviewing` when armed and `reviewed` when the balance is consumed.

For the experimental policy, the [candidate tracker](promotion/candidates.mjs)
keeps the original entry, branch and return observations behind each
private binding. A new stable transfer or a larger Tier 1 body can
wake a related pair at the next slice boundary. Each CPU tracks up to
64 pairs, with at most 16 pending jobs and two in flight per pair.
The compiler describes emitted blocks and guarded successors using
request indices in the optional `pulmu:path` section. A larger body
must earn back its additional compilation, linking and code cost
after subtracting savings from the live path. Installation checks the
original bindings and code pages again. A superseded head on another
page is restored only after its replacement is callable.

A loop can also follow two busy arms back to the same entry. The
selector walks measured edges forward from the entry and backward
from its incoming edges. It keeps the intersection only when it
contains both ends of the observed handoff and both arms of a split.
Each block checks its own budget. A side exit with exactly zero fuel
reports budget exhaustion. Other entries keep their original bindings.

The selector has no floating point prerequisites. The backend can
specialize x87, vector and memory operations that occur on the chosen
path. At installation the dispatcher subtracts the crossings already
served by Tier 1, reads frame traffic from the new module and charges
compilation, linking and recent recovery costs. Use the same build with
the `worker`, `loop` and `paths` benchmark policies to check the actual
return, including the cost of collecting block counts.

For a stable crossing, the dispatcher can time repeated visits to the
same entry within one uninterrupted chain. The interval includes other
bodies and dispatch. A slice with fewer than 8,192 instructions left
cannot start a window. The dispatcher discards a partial window on a
yield and can restore a retained Tier 1 entry after two separate
groups of slower windows. Without enough matched windows it makes
no timing decision. After restoring a baseline, the dispatcher
can nominate the same entry once more if a different destination
meets the stability and cost thresholds. It cannot nominate the
losing transfer again. The `paths` policy keeps this history on the CPU.

The default browser policy (`tier2: "auto"`) first [prices a
promotion](promotion/budget.mjs) against the live code and remaining
visits. A worker uses the [lifted blocks](specialize/selection.mbt)
to decide which additional proof to attempt within that budget. It can
choose a PE32 call cycle, a return boundary, an AMD64 loop window or
the ordinary path. If the expected savings fall short, Tier 1 keeps
running. The CPU checks the worker's `pulmu:passes` result, code pages
and entry owners before replacing a link.

[Execution feedback](promotion/feedback.mjs) can restore a lost Tier 1
link when an open prefix repeatedly takes a different first edge. It
also informs the next nomination and the [file profile](../tier3/README.md).
An isolated guard exit resumes at the committed PC. All modes retain
the common frame and use the same instruction budget. Set `tier2: true`
for explicit page promotion (`promote` without packs, `full` with packs).

The narrower `loop` policy uses sampled Tier 1 crossings
without per-page promotion counters. The [call loop planner](trace/call_loop.mbt)
follows a PE32 caller, a callee and a nested leaf through the observed
block boundaries. If the second branch still lacks the target of a direct
call or its continuation, Tier 1 can keep joining the missing blocks.
A later crossing can nominate the expanded path. Only the callee's entry
changes. The [Wasm loop](../compiler/backend/wasm/call_loop.mbt)
checks the budget for the primary path at its header. A second branch
can stay in the same function if its blocks lead back to the caller.
It checks the budget for each block and for the remaining caller code.
When removing the outer backedge yields a forward layout, the emitter
can inline small shared leaves at each direct call. It keeps the original
block indices for SSA and stack proofs. A return still reads the guest
stack and tests the actual address against its own continuation. Other
layouts use indexed branches. Side exits retain the committed CPU state
and use existing dispatch links.

Every incoming edge must agree on the stack displacement before the
loop can reuse a private stack translation. A missing lease restores
ordinary memory accesses and the flags needed by a faulting comparison.
The [x87 emitter](../compiler/backend/wasm/x87.mbt) carries tag checks
and known binary32 values down a single incoming edge. At joins and
backedges a mask tracks the representation of each logical cell. Raw
register access and every exit restore the 80-bit images, including
cells left empty by a pop.

**Handoff.** A promotion needs eligible observations and enough expected
work to justify its cost. The dispatcher [samples the result](promotion/trial.mbt).
A slower path or a failed guard can return execution to the baseline.
[Tier 3](../tier3/README.md) is an independent build step. There is no
runtime promotion from Tier 2 to Tier 3.
