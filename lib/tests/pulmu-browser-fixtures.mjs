// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";

export async function checkStandaloneCompiler({ base, call, evaluate, until }) {
  for (const fixture of ["hot", "threads", "locks", "branch", "math", "cycle", "guards", "retarget", "pages", "dispatch", "vary", "inline", "accessors", "thunk", "crt", "link", "pack", "alloc", "heap", "leaf"]) {
    await call("Page.navigate", { url: "about:blank" });
    await until(() => evaluate("location.href === 'about:blank'"));
    await call("Page.navigate", { url: base + "/tests/pulmu.html?" + fixture + "#quiet" });
    const status = await until(() => evaluate(`(() => {
      const output = document.querySelector("output#status");
      if (!output || output.textContent === "Running") return null;
      return { result: output.textContent, isolated: crossOriginIsolated };
    })()`), 2400);
    assert(status.isolated, fixture);
    assert.equal(status.result, "Exit code 42", fixture + " " + status.result);
    console.log("Browser Pulmu " + fixture + " passed");
  }
}
