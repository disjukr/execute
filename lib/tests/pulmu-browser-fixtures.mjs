// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";

export async function checkStandaloneCompiler({ base, call, evaluate, until }) {
  for (const fixture of ["hot", "threads", "locks", "branch", "math", "cycle", "guards", "retarget", "pages", "dispatch", "vary", "inline", "accessors", "thunk", "crt", "link", "pack", "alloc", "heap", "leaf"]) {
    await call("Page.navigate", { url: "about:blank" });
    await until(() => evaluate("location.href === 'about:blank'"));
    const trace = fixture === "hot";
    await call("Page.navigate", { url: base + "/tests/pulmu.html?" + fixture + (trace ? "" : "#quiet") });
    const status = await until(() => evaluate(`(() => {
      const output = document.querySelector("output#status");
      if (!output || output.textContent === "Running") return null;
      return { result: output.textContent, isolated: crossOriginIsolated };
    })()`), 2400);
    assert(status.isolated, fixture);
    assert.equal(status.result, "Exit code 42", fixture + " " + status.result);
    if (trace) {
      const {pool, tier2Retired, retired, charged} = await evaluate("pulmuStats()");
      assert.ok(BigInt(tier2Retired)>0n && BigInt(tier2Retired)<=BigInt(retired) && BigInt(retired)<=BigInt(charged), JSON.stringify({pool,tier2Retired,retired,charged}));
      assert.ok(pool.promotions > 0 && pool.built > 0, JSON.stringify(pool));
      assert.equal(pool.failed, 0);
      const entries = await evaluate("pulmuFunctions()");
      const measured = entries.reduce((sum, e) => sum + BigInt(e.retired), 0n);
      assert.equal(measured, BigInt(retired));
      assert.ok(entries.some(e => e.tier === "tier2" && e.image === "pulmu-hot.exe"));
      await call("Page.navigate", {url: base + "/tests/pulmu.html?hot&cached"});
      const restored = await until(() => evaluate(
        "location.search === '?hot&cached' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"
      ), 2400);
      assert.equal(restored, "Exit code 42");
      const fresh = await evaluate("pulmuStats().pool");
      assert.ok(fresh.restored > 0 && !fresh.failed, JSON.stringify(fresh));
      assert.ok(await evaluate("pulmuFunctions().some(e => e.cache === 'disk' && BigInt(e.retired) > 0n)"));
    }
    console.log("Browser Pulmu " + fixture + " passed");
  }
}
