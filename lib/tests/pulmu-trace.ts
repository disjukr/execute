import type { PulmuEvent } from "../browser/index";

// Leave the cross-worker telemetry disabled during normal timing runs.
export function collectPulmu(target: object) {
  const threads = new Map<string, Extract<PulmuEvent, {kind:"pulmuStats"}>>();
  const reasons = {entry:0, pdata:0, hot:0, profile:0, builtin:0};
  const startup = {ready:0, pending:0};
  let folded = 0, unrolled = 0, learned = 0, cycles = 0, replayed = 0, precompiled = 0;
  Object.assign(target, {
    pulmuStats() {
      let retired = 0n, cycleRetired = 0n, charged = 0n, calls = 0n, builtinCalls = 0n, misses = 0n;
      let precompiledRetired = 0n;
      for (const t of threads.values()) {
        retired += t.retired;
        cycleRetired += t.cycleRetired;
        precompiledRetired += t.precompiledRetired;
        charged += t.charged;
        calls += t.calls;
        builtinCalls += t.builtinCalls;
        misses += t.misses;
      }
      return {
        retired:String(retired), cycleRetired:String(cycleRetired), charged:String(charged),
        calls:String(calls), builtinCalls:String(builtinCalls), precompiledRetired:String(precompiledRetired),
        misses:String(misses),
        threads:threads.size, learned, cycles, replayed, folded, unrolled, precompiled,
        reasons:{...reasons}, startup:{...startup},
      };
    },
  });
  return (event: PulmuEvent) => {
    if (event.kind === "pulmuStats") {
      threads.set(event.group + "/" + event.pid + "/" + event.tid, event);
      if (!event.final) return;
    } else if (event.kind === "pulmuCompiled") {
      ++reasons[event.reason];
      if (event.precompiled) ++precompiled;
      if (event.startup) ++startup[event.startup];
      folded += event.foldedLoops;
      unrolled += event.unrolledLoops;
    } else if (event.kind === "pulmuCycle") {
      ++cycles;
      if (event.replay) ++replayed;
    } else ++learned;
    console.debug("Pulmu", event);
  };
}
export const tracePulmu = globalThis.location?.hash === "#trace-pulmu" ? collectPulmu(window) : undefined;
