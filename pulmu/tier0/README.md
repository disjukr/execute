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

**Handoff.** A matching installed body can take over at a block boundary.
Heat and estimated cost drive [baseline compilation](../tier1/README.md).
While a worker compiles, Tier 0 can keep executing. Faults and budget stops
return the committed frame to the caller. The [reference interpreter](../reference/interpreter/)
runs only in tests.
