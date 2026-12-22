import type { PulmuEvent } from "../browser/index";

// Leave the cross-worker telemetry disabled during normal timing runs.
export const tracePulmu = location.hash === "#trace-pulmu"
  ? (event: PulmuEvent) => console.debug("Pulmu", event)
  : undefined;
