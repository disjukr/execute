// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";

export async function checkStandaloneCompiler({ base, call, evaluate, until, workerCount }) {
  for (const fixture of ["hot", "threads", "waits", "locks", "mappings", "mappings32", "branch", "math", "cycle", "guards", "retarget", "pages", "dispatch", "vary", "inline", "accessors", "thunk", "crt", "link", "pack", "alloc", "heap", "leaf"]) {
    await call("Page.navigate", { url: "about:blank" });
    await until(() => evaluate("location.href === 'about:blank'"));
    const expectedImage = {
      crt: "ucrtbase.dll", leaf: "ntdll.dll", link: "kernelbase.dll", branch: "shlwapi.dll",
    }[fixture];
    const mappings = fixture === "mappings" || fixture === "mappings32";
    const trace = fixture === "hot" || fixture === "threads" || mappings || !!expectedImage;
    const before=workerCount?.();
    await call("Page.navigate", { url: base + "/tests/pulmu.html?" + fixture + (trace ? "" : "#quiet") });
    const status = await until(() => evaluate(`(() => {
      const output = document.querySelector("output#status");
      if (!output || output.textContent === "Running") return null;
      return { result: output.textContent, isolated: crossOriginIsolated };
    })()`), 2400);
    assert(status.isolated, fixture);
    assert.equal(status.result, "Exit code 42", fixture + " " + status.result);
    if (fixture==="waits" && workerCount) {
      // Five initial workers and a new instance for each of the four long
      // waits. Short and alertable waits keep the current worker alive.
      assert.equal(workerCount()-before,9,"idle Windows thread resumes");
    }
    if (mappings) {
      const threads = await evaluate("pulmuThreads()");
      assert.ok(threads.filter(t => BigInt(t.charged) > 0n).length >= 3,
        fixture + " writer and two readers");
    } else if (fixture === "threads") {
      const threads = await evaluate("pulmuThreads()");
      assert.ok(threads.length >= 2);
      // There is no table before the first real thread registration.
      // A worker must actually publish a decode in this process.
      const rows = threads.map(t => t.transfers).filter(Boolean);
      assert.ok(rows.some(row => row.tapeLookups > 0 && row.tapePublished > 0));
      for (const row of rows) {
        assert.ok(row.tapePredicted <= row.tapeHits && row.tapeHits <= row.tapeLookups);
        assert.ok(row.tapePublished + row.tapeHits <= row.tapeLookups);
      }
    } else if (expectedImage) {
      // Downloading a pack or installing a function does not prove that
      // an instruction actually retired through the precompiled route.
      const {precompiledRetired,retired,charged} = await evaluate("pulmuStats()");
      const entries = await evaluate("pulmuFunctions().filter(e => e.tier === 'aot')");
      const aot = entries.reduce((sum, e) => sum + BigInt(e.retired), 0n);
      assert.equal(aot, BigInt(precompiledRetired), fixture);
      assert.ok(aot <= BigInt(retired) && BigInt(retired) <= BigInt(charged), fixture);
      assert.ok(entries.some(e => e.image === expectedImage && BigInt(e.retired) > 0n),
        fixture + " never ran precompiled code from " + expectedImage);
    } else if (fixture === "hot") {
      const {pool, baseline, tier2Retired, retired, charged} = await evaluate("pulmuStats()");
      assert.ok(baseline?.worker && baseline.installed && !baseline.failed, JSON.stringify(baseline));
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
