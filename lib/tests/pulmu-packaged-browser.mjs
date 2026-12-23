// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { pulmuImageKey } from "../browser/pe.js";

export async function checkPackagedCompiler({ dir, server, jitOnlyServer, jitOnlyRequests, call, evaluate, until }) {
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html`,
  });
  assert.equal(await until(() =>
    evaluate("location.pathname.endsWith('/pulmu.html') && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const pulmu = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(pulmu.retired) > 0, "Pulmu must run guest instructions");
  assert.ok(Number(pulmu.ready || pulmu.pending) > 0, "Expected a verified startup translation");
  assert.ok(pulmu.compiled.split(",").includes("pdata"), "Expected the containing AMD64 function");
  assert.equal(pulmu.backward, "yes", "The hot interior entry must cover its earlier return path");
  assert.equal(pulmu.profiled, "yes");
  assert.ok(await evaluate("window.pulmuStats().cache.stored > 0"), "Expected a hot module in IndexedDB");
  console.log("Pulmu executed", pulmu.retired, "AMD64 instructions in a PE with unwind metadata");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?warm`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?warm' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const warm = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(warm.retired) > 0 && Number(warm.charged) >= Number(warm.retired) &&
    warm.compiled.split(",").includes("profile"),
    "Expected an AMD64 translation from the preceding launch profile");
  const cached = await evaluate("window.pulmuStats().cache");
  assert.ok(cached.disk > 0 && cached.disk <= cached.lookups, "Expected a verified persisted module");
  console.log("Reused", cached.disk, "Pulmu modules across launches");
  // Corrupt only this fixture's binaries. Keep its startup hints intact.
  // A fresh worker must compile the mapped code and repair the bad rows.
  const damaged = await call("Runtime.evaluate", {awaitPromise:true, returnByValue:true,
    expression:"(" + (image => new Promise((resolve,reject) => {
      const request = indexedDB.open("execute-pulmu");
      request.onerror = () => reject(request.error);
      request.onsuccess = () => {
        const db = request.result;
        const tx = db.transaction("modules","readwrite");
        let count = 0;
        const scan = tx.objectStore("modules").openCursor(IDBKeyRange.bound([image],[image,[]]));
        scan.onsuccess = () => {
          const cursor = scan.result;
          if (!cursor) return;
          const row = cursor.value;
          row.wasm[0] ^= 1;
          cursor.update(row);
          ++count;
          cursor.continue();
        };
        tx.oncomplete = () => { db.close(); resolve(count); };
        tx.onabort = () => reject(tx.error);
      };
    })).toString() + ")(" + JSON.stringify(pulmuImageKey(readFileSync(join(dir,"tests/pulmu.exe")))) + ")"});
  assert.ok(damaged.result.value > 0);
  await call("Page.navigate", {url:`http://127.0.0.1:${server.address().port}/tests/pulmu.html?repair`});
  assert.equal(await until(() => evaluate(
    "location.search === '?repair' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"
  )), "Exit code 42");
  const repaired = await evaluate("window.pulmuStats().cache");
  assert.ok(repaired.stored > 0 && repaired.disk < repaired.lookups, "Expected a cache miss and repair");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?threads`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?threads' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  assert.ok(Number(await evaluate("document.querySelector('#status').dataset.threads")) >= 2);
  async function checkAttribution() {
    const threads = await evaluate("window.pulmuThreads()");
    assert.ok(threads.some(t => t.entries > 0));
    for (const t of threads) assert.equal(t.attributed,t.retired,t.thread);
  }
  await checkAttribution();
  const {misses, invalidated} = await evaluate("({...document.querySelector('#status').dataset})");
  // Both sum and its interior loop may cover the changed immediate.
  // Budget or TLB misses do not invalidate a translation.
  assert.ok(Number(invalidated) > 0 && Number(invalidated) <= 2 && Number(invalidated) <= Number(misses),
    "An obsolete function should retire on its first mismatch");
  console.log("Multiple Pulmu workers observed a synchronized change outside the hot block");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?cycle`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?cycle' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const cycle = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(cycle.cycle) >= 2 && Number(cycle.cycleRetired) > 0 &&
    Number(cycle.cycleRetired) <= Number(cycle.retired), "Expected a trace spanning a call and return");
  console.log("Pulmu executed", cycle.cycleRetired, "AMD64 instructions across function boundaries");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?cycle&warm`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?cycle&warm' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const replay = await evaluate("({...document.querySelector('#status').dataset})");
  assert.equal(replay.replayed,"yes","Expected a cycle from the previous launch");
  assert.ok(await evaluate("window.pulmuStats().cache.traceHits > 0"), "Expected a persistent cycle Wasm hit");
  assert.ok(Number(replay.cycleRetired) > 0);
  async function runPulmuFixture(query) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html${query}`,
    });
    assert.equal(await until(() => evaluate(
      `location.search === "${query}" && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`
    )), "Exit code 42");
    return evaluate("window.pulmuStats()");
  }
  await runPulmuFixture("?pages");
  assert.ok(await evaluate(`window.pulmuFunctions().some(r => r.image === "pulmu-pages.exe" &&
    (r.rva & 4095) === 4088 && Number(r.longest) >= 7)`),
    "A cold arm on the continuation page must not prevent entry into the full comparison");
  await runPulmuFixture("?guards");
  await runPulmuFixture("?guards&warm");
  assert.ok(await evaluate(`window.pulmuFunctions().some(r => r.image === "pulmu-guards.exe" &&
    Number(r.skipped) > Number(r.misses) && Number(r.calls) > 0)`),
    "Repeated page splits should back off, then resume on the same PC for aligned loads");
  const changedTarget = await runPulmuFixture("?retarget");
  assert.ok(changedTarget.cycles >= 2 && changedTarget.cache.traceStores >= 2 && Number(changedTarget.cycleRetired) > 0 &&
    await evaluate("Number(document.querySelector('#status').dataset.invalidated) > 0"),
    "A changed indirect call should retire the stale path and learn a new one");
  const rebound = await runPulmuFixture("?retarget&warm");
  assert.ok(rebound.replayed > 0 && rebound.cache.traceHits >= 2 &&
    await evaluate("Number(document.querySelector('#status').dataset.invalidated) === 1"),
    "Both targets should reuse Wasm with only the actual target switch invalidating a trace");
  const alternating = await runPulmuFixture("?vary");
  const repeated = await runPulmuFixture("?vary&warm");
  assert.ok(Number(repeated.cycleRetired) > 0, "Expected a trace across alternating jump targets");
  if (alternating.cache.traceStores)
    assert.ok(repeated.cache.traceHits > 0, "Expected to replay both targets in order");
  for (const query of ["?thunk","?thunk&warm"]) {
    const stats = await runPulmuFixture(query);
    assert.ok(stats.forwards > 0 && Number(stats.inlinedRetired) > 0, "Expected live import inlining");
    if (query.endsWith("warm"))
      assert.ok(stats.replayed > 0 && stats.cache.traceHits > 0, "Expected a cached import path on relaunch");
  }
  // The cold compiler can finish near the end of this short program.
  // Allow the recorded entry points to make the full cycle hot on relaunch.
  let leafRetired = 0;
  for (const query of ["?leaf","?leaf&warm"])
    leafRetired += Number((await runPulmuFixture(query)).cycleRetired);
  assert.ok(leafRetired > 0, "Expected a trace across application and ntdll code");
  console.log("Pulmu traced the guest's Win64 last-error calls across DLL boundaries");
  const accessors = await runPulmuFixture("?accessors&jit");
  assert.equal(accessors.cache.inline,7);
  assert.equal(accessors.retired,accessors.precompiledRetired);
  assert.deepEqual(accessors.packs.files,[]);
  const used = await evaluate(`window.pulmuFunctions().filter(r => r.cache === "inline" && +r.retired > 0)`);
  assert.equal(used.filter(r => r.image === "ntdll.dll").length,5);
  assert.equal(used.filter(r => r.image === "kernel32.dll").length,2);
  console.log("All seven Win64 TEB accessors ran without a compiler worker or DLL pack");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?crt`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?crt' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const crt = await evaluate("({...document.querySelector('#status').dataset})");
  assert.ok(Number(crt.precompiled) > 0 && Number(crt.precompiledRetired) > 0 &&
    Number(crt.precompiledRetired) <= Number(crt.retired), "Expected precompiled Win64 CRT execution");
  console.log("Bundled CRT modules retired", crt.precompiledRetired, "guest instructions");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${jitOnlyServer.address().port}/tests/pulmu.html?crt&jit&twice`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?crt&jit&twice' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const directCrt = await evaluate("({...document.querySelector('#status').dataset})");
  assert.equal(directCrt.groups, "2", "Isolated launches can reuse guest PIDs and TIDs");
  assert.equal(directCrt.threads, "2");
  assert.ok(Number(directCrt.precompiledRetired) > 0);
  assert.equal(directCrt.retired, directCrt.precompiledRetired);
  assert.equal(directCrt.profiled, undefined);
  assert.equal(jitOnlyRequests.size, 0, "Explicit opt-out must skip the compiler");
  assert.ok(directCrt.compiled.split(",").every(reason => reason === "builtin"));
  console.log("With background compilation disabled the JIT ran", directCrt.precompiledRetired, "instructions in bundled CRT modules");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${jitOnlyServer.address().port}/tests/pulmu.html?pack&jit`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?pack&jit' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const packed = await evaluate("window.pulmuStats()");
  assert.ok(packed.cache.pack > 0 && Number(packed.packedRetired) > 0);
  assert.ok(packed.packs.files.includes("pulmu-runtime.bin") && packed.packs.compressed > 0 &&
    packed.packs.size > packed.packs.compressed && packed.packs.elapsed >= 0);
  const indexes = packed.packs.files.filter(name=>!name.endsWith("-extra.bin"));
  assert.equal(indexes.length,new Set(indexes).size);
  assert.equal(packed.retired,packed.precompiledRetired);
  assert.equal(jitOnlyRequests.size,0);
  console.log("Lazy DLL modules executed",packed.packedRetired,"instructions without the compiler");
  await call("Page.navigate", {
    url: `http://127.0.0.1:${jitOnlyServer.address().port}/tests/pulmu.html?link&jit`,
  });
  assert.equal(await until(() =>
    evaluate("location.search === '?link&jit' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]"),
  ), "Exit code 42");
  const linked = await evaluate("window.pulmuFunctions()");
  await checkAttribution();
  assert.ok(linked.some(row => row.linked && Number(row.longest) >= 13 && row.image === "kernelbase.dll"));
  assert.equal(linked.reduce((sum,row) => sum + BigInt(row.retired),0n),BigInt(await evaluate("window.pulmuStats().retired")));
  assert.equal(jitOnlyRequests.size,0);
  console.log("Packaged SID accessors executed their linked leaf and preserved the guest's last error");
  for (const fixture of ["heap", "alloc", "locks"]) {
    await call("Page.navigate", {
      url: `http://127.0.0.1:${server.address().port}/tests/pulmu.html?${fixture}`,
    });
    assert.equal(await until(() =>
      evaluate(`location.search === '?${fixture}' && document.querySelector('#status')?.textContent?.match(/^(?!Running$).+/)?.[0]`),
    ), "Exit code 42", fixture);
    const count = await evaluate("Number(document.querySelector('#status').dataset.builtinCalls)");
    assert.ok(count > 0, "Expected guarded Win64 " + fixture + " calls");
    console.log("Win64", fixture, "completed with", count, "verified DLL calls");
  }
}
