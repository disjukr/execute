// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { existsSync, mkdirSync, realpathSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { basename, join } from "node:path";
import { parseArgs } from "node:util";
import { writePulmuTraining } from "./pulmu-training.mjs";
import { fixtureServer, withDesktopBrowser } from "../lib/tests/desktop-browser.mjs";
import { appServer } from "./windows-apps.mjs";
import { godotInputs } from "./windows-godot.mjs";
import { windowsTestRuntime } from "./windows-test-runtime.mjs";

const {values} = parseArgs({options:{
  godot:{type:"boolean"}, hot:{type:"boolean"}, dispatch:{type:"boolean"}, pages:{type:"boolean"},
  inline:{type:"boolean"}, guards:{type:"boolean"}, vary:{type:"boolean"}, dll:{type:"string"},
  exe:{type:"string"}, iterations:{type:"string"}, runtime:{type:"string"}, "compare-cache":{type:"boolean"},
  "aot-profile":{type:"string"}, "trace-dir":{type:"string"}, baseline:{type:"string"}, rebuild:{type:"boolean"}, rounds:{type:"string"}, split:{type:"boolean"}, detail:{type:"boolean"}, help:{type:"boolean"},
}});
if (values.help) {
  console.log("pnpm bench:pulmu [--hot | --dispatch | --vary | --guards | --pages | --inline | --dll teb|heap|alloc|crt|pack|link|branch|math|thunk | --godot [--exe PATH] [--iterations N] [--split]] [--rounds N] [--detail] [--aot-profile FILE] [--runtime DIR | --rebuild] [--baseline DIR]\n"+
    "Compare warmed AMD64 launches in a temporary headless Chrome profile. Default 5 pairs, 50000 GDScript iterations.\n"+
    "Use --compare-cache to keep Pulmu on and compare empty and trained profiles, including saved Wasm.\n"+
    "Use --trace-dir DIR to save cold.json, warm.json and the separate untraced samples in timings.json.");
  process.exit(0);
}
const training = values["aot-profile"] ? [] : undefined;
const dlls = {
  teb:{fixture:"leaf", description:"Win64 ntdll, 2,000,000 checked last-error calls"},
  heap:{fixture:"heap", description:"Win64 ntdll, 400,000 checked heap calls"},
  alloc:{fixture:"alloc", description:"Win64 UCRT, 100,000 checked allocation cycles"},
  crt:{fixture:"crt", description:"Win64 UCRT, 400,000 length and comparison calls across pages"},
  pack:{fixture:"pack", description:"Win64 UCRT, 300,000 string searches in lazy DLL modules"},
  link:{fixture:"link", description:"Win64 KernelBase, 300,000 SID field lookups with last-error checks"},
  branch:{fixture:"branch", description:"Win64 Shlwapi, 300,000 decimal, hexadecimal and rejected string conversions"},
  math:{fixture:"math", description:"Win64 UCRT, 1,500,000 checked floor, modf, sign and sign-copy calls"},
  thunk:{fixture:"thunk", description:"Win64 UCRT, 1,000,000 variable-length calls through an import jump"},
};
if (values.dll !== undefined && !Object.hasOwn(dlls,values.dll)) throw Error("Expected --dll "+Object.keys(dlls).join(", "));
const dll = dlls[values.dll];
const cases = {
  hot:"AMD64 overlapping loads, 8,000,000 iterations",
  dispatch:"AMD64 shared register jump, 2,000,000 calls",
  vary:"AMD64 single caller with alternating jump targets, 2,000,000 calls",
  pages:"AMD64 page-straddling comparison, 2,000,000 calls",
  guards:"AMD64 split then aligned data access, 2,000,000 calls",
  inline:"AMD64 indirect call and return, 2,000,000 iterations",
};
const selected = Object.keys(cases).filter(key => values[key]);
if (selected.length + Number(!!dll) + Number(!!values.godot) > 1)
  throw Error("Choose one of --dll, --godot, --"+Object.keys(cases).join(", --"));
const fixture = dll?.fixture ?? selected[0];
if (values.exe && !values.godot) throw Error("--exe requires --godot");
if (values.split && !values.godot) throw Error("--split requires --godot");
if (values.iterations !== undefined && !values.godot) throw Error("--iterations requires --godot");
const iterations = Number(values.iterations ?? 50000);
if (!Number.isSafeInteger(iterations) || iterations <= 0) throw Error("Expected a positive integer for --iterations");
const sum = BigInt(iterations) * BigInt(iterations - 1) / 2n;
if (sum > 0x7fffffffffffffffn) throw Error("The expected sum must fit in a signed GDScript integer");
if (values.rebuild && values.runtime) throw Error("Choose --runtime or --rebuild");
const rounds = Number(values.rounds ?? 5);
if (!Number.isSafeInteger(rounds) || rounds <= 0) throw Error("Expected a positive number of rounds");
const baseline = values.baseline === undefined ? undefined : realpathSync(values.baseline);
if (baseline && (!existsSync(join(baseline,"assets/pulmu.wasm")) || !existsSync(join(baseline,"process-group.js"))))
  throw Error("Expected a Pulmu runtime directory for --baseline");
const runtime = realpathSync(values.runtime ?? windowsTestRuntime(values.rebuild));
const godot = values.godot;
if (!existsSync(join(runtime,"assets/pulmu.wasm")) || !existsSync(join(runtime,"tests/pulmu.html")))
  throw Error("Build the current runtime with --with-tests");
if (fixture && !existsSync(join(runtime,"tests/pulmu-"+fixture+".exe")))
  throw Error("Rebuild the runtime to include the requested fixture");

function godotPage(dir,pulmu) {
  // Supply only the local executable and in-memory project files. Run through
  // the normal isolated desktop with a fresh writable drive on every load.
  const data = godotInputs({manager:true, exe:values.exe});
  const {manifest} = data;
  manifest.pulmu = pulmu;
  manifest.shortcuts[0].args = ["--headless","--path","C:\\Project","--script","res://check.gd"];
  // Two lazy file reads bracket the loop without a guest clock or per-call
  // tracing. Leave these reads out of the default launch benchmark.
  const marker = path => values.split ? ['    FileAccess.get_file_as_string("res://'+path+'")'] : [];
  const files = [
    ["project.godot",'config_version=5\n[application]\nconfig/name="Pulmu"\n'],
    ["check.gd",[
      "extends SceneTree","func _initialize():","    var sum: int = 0",
      ...marker("begin.txt"),
      "    for i in range("+iterations+"):","        sum += i",
      ...marker("finish.txt"),
      "    quit(42 if sum == "+sum+" else 37)","",
    ].join("\n")],
  ];
  if (values.split) files.push(["begin.txt","begin"],["finish.txt","finish"]);
  for (const [path,text] of files) {
    const bytes = Buffer.from(text);
    manifest.files.push({path:"C:\\Project\\"+path,size:bytes.length});
    data.inputs.push(bytes);
  }
  const index = path => manifest.files.findIndex(f => f.path === path);
  const resources = [manifest.shortcuts[0].path,...files.slice(1).map(([name]) => "C:\\Project\\"+name)].map(index);
  return {...appServer(dir,data), resources};
}

const compareCache = values["compare-cache"];
const reference = compareCache ? "fresh" : "jit";
const baseReference = compareCache ? "baseFresh" : "baseJit";

function targets(dir) {
  if (godot) return {jit:godotPage(dir,false),pulmu:godotPage(dir,true),
    ...(compareCache && {fresh:godotPage(dir,true)})};
  // Use exactly the same test page and PE for both runtimes, including
  // baselines built before the fixture existed. Keep origins separate.
  function origin() {
    const tests = fixtureServer(runtime);
    if (dir === runtime) return tests;
    const assets = fixtureServer(dir);
    return createServer((req,res) =>
      (req.url.startsWith("/tests/") ? tests : assets).emit("request",req,res));
  }
  const server = origin();
  const entry = "/tests/pulmu.html?" + (fixture ? fixture+"&" : "");
  return {jit:{server,entry:entry+"jit"},pulmu:{server,entry:entry+"warm&pulmu"},
    ...(compareCache && {fresh:{server:origin(),entry:entry+"warm&pulmu"}})};
}
const pages = targets(runtime);
if (baseline) {
  console.log("Current runtime",runtime);
  const prev = targets(baseline);
  pages[baseReference] = prev[reference];
  pages.basePulmu = prev.pulmu;
}
const labels = {jit:"JIT",pulmu:"Pulmu",baseJit:"Baseline JIT",basePulmu:"Baseline Pulmu",
  fresh:"Fresh Pulmu",baseFresh:"Baseline fresh Pulmu"};
const servers = [...new Set(Object.values(pages).map(p => p.server))];
const median = values => {
  const xs = [...values].sort((a,b) => a-b);
  return (xs[(xs.length-1)>>1]+xs[xs.length>>1])/2;
};
const ms = v => v.toFixed(2) + " ms";
console.log(godot ? "Godot Win64, navigation to checked GDScript exit ("+iterations+" iterations, includes local file loading)"
  : (dll?.description ?? cases[fixture] ?? "AMD64 register sum, 32,000,000 iterations")+
    ", process-group start to checked exit (assets loaded)");
await withDesktopBrowser(servers, async ({call,evaluate,until}) => {
  const linkedFixture = values.dll === "link" || values.dll === "branch";
  async function run(name, trace = false, snapshot) {
    // Consecutive samples may use the same URL. Force a new document,
    // including when switching between tracing and timed runs.
    await call("Page.navigate",{url:"about:blank"});
    await until(() => evaluate("location.href === 'about:blank'"));
    const {server,entry} = pages[name];
    const url = "http://127.0.0.1:"+server.address().port+entry+
      (godot ? (trace ? "#trace-pulmu" : "") : (trace ? "" : "#quiet"));
    // Only the dedicated loopback origin in this disposable browser profile
    // starts empty. Leave HTTP caches and the trained origin untouched.
    if (name === "fresh" || name === "baseFresh")
      await call("Storage.clearDataForOrigin",{origin:new URL(url).origin,storageTypes:"indexeddb"});
    await call("Page.navigate",{url});
    const result = await until(() => evaluate('('+(() => {
      const out = document.querySelector("output");
      if (!out) return null;
      const data = out.dataset;
      const error = data.error || document.querySelector("dialog[open]")?.innerText;
      if (error || data.exitCode !== undefined)
        return {code:data.exitCode, error, ms:Number(data.elapsed), stats:window.pulmuStats?.()};
      if (out.id !== "status" || out.textContent === "Running") return null;
      return {code:out.textContent.replace(/^Exit code /,""), ms:Number(data.elapsed), stats:window.pulmuStats?.() ?? {
        retired:data.retired, charged:data.charged, learned:data.profiled === "yes",
        builtinCalls:data.builtinCalls, precompiledRetired:data.precompiledRetired,
        precompiled:Number(data.precompiled ?? 0),
        startup:{ready:Number(data.ready ?? 0),pending:Number(data.pending ?? 0)},
        reasons:{profile:data.compiled?.split(",").filter(s=>s==="profile").length},
      }};
    }).toString()+')()'),godot ? 3600 : dll ? 1200 : 300);
    if (result.error) throw Error(result.error);
    assert.equal(result.code, "42", name+" guest failed, got "+result.code);
    assert.ok(result.ms > 0 && Number.isFinite(result.ms));
    if (godot && !trace) {
      // Installed files load lazily. Observe resource boundaries after exit,
      // with no guest logging or per-slice instrumentation during the run.
      const [loaded,requested,begin,finish] = await evaluate('('+((indices) => {
        const timing = i => performance.getEntriesByName(new URL("app-inputs/"+i, location.href).href)[0];
        return indices.map((i,n) => n === 0 ? timing(i)?.responseEnd : timing(i)?.startTime);
      }).toString()+')('+JSON.stringify(pages[name].resources)+')');
      assert.ok(loaded > 0 && requested >= loaded && result.ms >= requested,
        "Missing or unordered executable and script resource timings");
      result.phases = [loaded,requested-loaded,result.ms-requested];
      if (values.split) {
        assert.ok(begin >= requested && finish > begin && result.ms >= finish,
          "Missing or unordered GDScript marker requests");
        result.loop = finish-begin;
        result.shutdown = result.ms-finish;
      }
    }
    if (trace) {
      const stats = result.stats;
      assert.ok(Number(stats?.retired)>0 && Number(stats.charged)>=Number(stats.retired),
        "No verified Pulmu execution. Check that the runtime matches this checkout.");
      console.log("  "+labels[name]+" "+stats.retired+" / "+stats.charged+" charged instructions ("+
        (100*Number(stats.retired)/Number(stats.charged)).toFixed(1)+"%), "+
        (stats.reasons.profile ?? 0)+" from profile, startup "+(stats.startup?.ready ?? 0)+
        " ready + "+(stats.startup?.pending ?? 0)+" pending"+
        (stats.cycleRetired === undefined ? "" :
          ", "+stats.cycleRetired+" in "+stats.cycles+" compiled cycles, "+stats.replayed+" traces replayed")+
        (Number.isFinite(Number(stats.builtinCalls)) ? ", "+stats.builtinCalls+" verified DLL calls" : "")+
        (!stats.precompiled ? "" : ", "+stats.precompiledRetired+" instructions in "+stats.precompiled+" precompiled modules"));
      if (stats.cache?.pack)
        console.log("    Lazy DLLs   "+stats.packedRetired+" instructions in "+stats.cache.pack+" entries");
      if (stats.packs?.files.length) {
        const {files,extra,compressed,size,elapsed} = stats.packs;
        console.log("    DLL packs   "+files.length+" chunks including "+extra+" extra   "+compressed+
          " compressed / "+size+" decoded bytes   "+elapsed.toFixed(2)+" ms summed across reads");
      }
      if (stats.tiers?.tier2)
        console.log("    Tier 2   "+stats.tier2Retired+" instructions in "+stats.tiers.tier2+" entries, "+stats.reasons.promote+" promotions");
      if (stats.paths)
        console.log("    Inlined   "+stats.inlinedRetired+" instructions in "+stats.paths+" paths including "+(stats.forwards ?? 0)+" indirect jumps");
      if (stats.execution?.cpuMs) {
        const {cpuMs,pulmuMs,serviceMs,installMs} = stats.execution;
        const c = stats.compilation;
        const pool = stats.pool;
        if (pool?.jobs) {
          console.log("    Pool   "+pool.built+" built   "+pool.restored+" restored   "+pool.unchanged+" unchanged   "+
            pool.unsupported+" unsupported   "+pool.failed+" failed   "+pool.cancelled+" cancelled   "+pool.abandoned+" abandoned");
          console.log("    Worker effort   "+ms(pool.elapsed)+" including "+ms(pool.discardedMs)+" discarded   "+
            pool.promotions+" promotion jobs "+ms(pool.promotionMs));
          if (pool.expectedCostMs) console.log("    Published promotion forecasts   "+ms(pool.expectedCostMs)+
            " estimated cost   "+ms(pool.expectedSavingsMs)+" expected savings over a further observation window");
        }
        console.log("    Traced worker time (ms)   kwemu "+(cpuMs-pulmuMs).toFixed(2)+
          "   Pulmu "+pulmuMs.toFixed(2)+"   DLL dispatch "+serviceMs.toFixed(2)+"   install "+installMs.toFixed(2));
        if (c.jobs) {
          console.log("    "+c.jobs+" published job samples   "+c.live+"/"+c.nodes+" live IR nodes   "+c.wasmBytes+" Wasm bytes");
          if (values.detail && c.nodes) {
            const changes = ["constants","branches","pruned","reused","transfers","hoisted","hoistedProbes","guards","memoryPhis","subranges","scans"]
              .filter(key=>c[key]).map(key=>key+" "+c[key]);
            if (changes.length) console.log("    Optimizations   "+changes.join("   "));
          }
          if (c.fallthroughs) console.log("    Profile-guided fallthroughs   "+c.fallthroughs);
          console.log("    Peak in flight "+c.peak+"   mean queue "+(c.queueMs/c.jobs).toFixed(2)+" ms"+
            "   shared "+stats.cache.joined+" pending / "+stats.cache.memory+" in memory");
          if (stats.cache.lookups) console.log("    Persistent cache "+stats.cache.disk+"/"+stats.cache.lookups+
            " hits   "+stats.cache.stored+" saved   "+stats.cache.lookupMs.toFixed(2)+" ms in lookups");
          if (stats.cache.traceHits || stats.cache.traceStores)
            console.log("    Cached traces   "+stats.cache.traceHits+" reused   "+stats.cache.traceStores+" saved");
          console.log("    Compile (ms)   "+Object.entries({...c.timings,browser:c.browserMs})
            .map(([pass,ms]) => pass+" "+ms.toFixed(2)).join("   "));
        }
      }
      if (name === "pulmu" && (values.dll === "heap" || values.dll === "alloc"))
        assert.ok(Number(stats.builtinCalls)>0, "No verified heap gate calls");
      if ((name === "pulmu" || name === "jit") && values.dll === "crt")
        assert.ok(Number(stats.precompiledRetired)>0, "No precompiled UCRT execution");
      if ((name === "pulmu" || name === "jit") && (values.dll === "pack" || values.dll === "math" || linkedFixture))
        assert.ok(Number(stats.packedRetired)>0, "No lazy DLL execution");
      const save = snapshot && values["trace-dir"];
      if (save || values.detail || training || ((values.pages || values.guards) && name === "pulmu") || (linkedFixture && (name === "pulmu" || name === "jit"))) {
        const frame = await evaluate("window.pulmuSnapshot?.() ?? {entries:window.pulmuFunctions?.() ?? [],threads:window.pulmuThreads?.()}");
        const rows = frame.entries;
        if (save) {
          assert.ok(rows.length && frame.threads?.length, "Rebuild the test runtime for detailed Pulmu diagnostics");
          mkdirSync(save,{recursive:true});
          const file = join(save,snapshot+".json");
          writeFileSync(file,JSON.stringify({stats,...frame})+"\n");
          console.log("    Saved",file);
        }
        if (training && name === "pulmu") training.push(...rows.filter(r => r.training));
        if (values.guards && name === "pulmu" && snapshot === "warm") {
          assert.ok(rows.some(r => r.image === "pulmu-guards.exe" && Number(r.skipped) > Number(r.misses) &&
            Number(r.calls) > 0), "Expected repeated split loads to back off and aligned loads to resume at the same PC");
        }
        if (values.pages && name === "pulmu") {
          const crossing = rows.filter(r => r.image === "pulmu-pages.exe" && (r.rva & 4095) === 4088);
          assert.ok(crossing.some(r => Number(r.longest) >= 7 && Number(r.retired) > 0),
            "Expected the full comparison to execute across the page boundary");
        }
        if (values.detail && rows.length) {
          console.log("    Worker ms  image+RVA  tier/source  calls  retired  misses  trace  longest");
          for (const row of rows.slice(0,20)) {
            const {elapsed,image,rva,tier,cache,linked,calls,retired,misses,traced,longest} = row;
            console.log("    "+elapsed.toFixed(2).padStart(8)+"  "+(image || "?")+"+0x"+rva.toString(16)+
              "  "+tier+"/"+(cache ?? "fresh")+(linked ? "+call" : "")+"  "+[calls,retired,misses,traced,longest].join("  "));
          }
        }
        if (linkedFixture && (name === "pulmu" || name === "jit"))
          assert.ok(rows.some(row => row.linked && Number(row.retired) > Number(row.traced) &&
            (values.dll !== "branch" || /shlwapi\.dll$/i.test(row.image))), "No linked DLL entry ran");
      }
      if (name === "jit") assert.equal(stats.retired, stats.precompiledRetired);
    }
    return result;
  }
  // Verify selection and execution separately so per-slice telemetry
  // cannot inflate the measured cost of one CPU tier.
  console.log("Unmeasured warm-up and profile verification");
  const packaged = ["crt","pack","link","branch","math","thunk"].includes(values.dll);
  await run("jit", packaged);
  const cold = await run("pulmu",true,"cold");
  assert.ok(cold.stats.learned, "No launch profile written");
  const warm = await run("pulmu",true,"warm");
  if (values.vary) {
    assert.ok(Number(warm.stats.cycleRetired) > 0, "No alternating dispatch cycle ran");
    if (cold.stats.cache.traceStores > 0)
      assert.ok(warm.stats.cache.traceHits > 0, "No cached alternating dispatch cycle reused");
  }
  if (values.dispatch) {
    assert.ok(warm.stats.forwards > 0 && Number(warm.stats.inlinedRetired) > 0, "No guarded register jump ran");
    if (cold.stats.cache.traceStores > 0)
      assert.ok(warm.stats.cache.traceHits > 0, "No cached register jump reused");
  }
  if (values.inline) {
    assert.ok(cold.stats.paths > 0 && Number(cold.stats.inlinedRetired)>0, "No live call inlining");
    assert.ok(warm.stats.replayed > 0 && Number(warm.stats.inlinedRetired)>0, "No inlined launch hint reused");
    assert.ok(cold.stats.cache.traceStores > 0 && warm.stats.cache.traceHits > 0, "Inlined Wasm not reused");
  }
  if (values.dll === "thunk") {
    assert.ok(cold.stats.forwards > 0 && Number(cold.stats.inlinedRetired) > 0, "No live import jump");
    assert.ok(warm.stats.forwards > 0 && warm.stats.replayed > 0 && warm.stats.cache.traceHits > 0 &&
      Number(warm.stats.inlinedRetired) > 0,
      "No inlined import jump reused");
  }
  if (values.hot) {
    assert.ok(cold.stats.reasons.promote > 0 && Number(cold.stats.tier2Retired)>0, "No live Tier 2 promotion");
    assert.ok(warm.stats.tiers.tier2 > warm.stats.reasons.promote && Number(warm.stats.tier2Retired)>0,
      "No Tier 2 launch hint reused");
  }
  assert.ok(warm.stats.reasons.profile > 0 || (packaged && Number(warm.stats.precompiledRetired)>0),
    "No profile-guided or precompiled DLL translation");
  if (baseline) {
    console.log("Warming baseline",baseline);
    await run(baseReference);
    await run("basePulmu",true);
    await run("basePulmu",true);
  }
  if (compareCache) {
    console.log("Checking isolated profile reset before timing fresh and trained Pulmu");
    // Seed the fresh origin once, then verify the next launch must relearn.
    await run("fresh");
    for (const name of baseline ? ["baseFresh","fresh"] : ["fresh"]) {
      const {stats} = await run(name,true);
      assert.ok(stats.learned && !stats.reasons.profile, name+" retained a launch profile");
    }
  }
  const names = baseline ? [baseReference,reference,"basePulmu","pulmu"] : [reference,"pulmu"];
  const times = Object.fromEntries(names.map(name=>[name,[]]));
  const samples = values["trace-dir"] ? [] : undefined;
  // Balance each build's position and the order of adjacent launches.
  const order = baseline ? [0,1,3,2] : [0,1];
  for (let round=0; round<rounds; ++round) {
    for (const i of order) {
      const name = names[(i+round)%names.length];
      const result = await run(name);
      times[name].push(result);
      if (samples) {
        const [loadMs,startupMs,scriptMs] = result.phases ?? [];
        samples.push({round:round+1,name,totalMs:result.ms,loadMs,startupMs,scriptMs,
          loopMs:result.loop,shutdownMs:result.shutdown});
      }
    }
    console.log("  "+(round+1)+"  "+names.map(n=>labels[n]+" "+ms(times[n].at(-1).ms)).join("  "));
  }
  function report(label, read) {
    function pair(a,b) {
      const first = median(times[a].map(read)), second = median(times[b].map(read));
      const wins = times[b].filter((p,i)=>read(p)<read(times[a][i])).length;
      console.log(label+"  "+labels[a]+" "+ms(first)+"  "+labels[b]+" "+ms(second)+"  "+
        labels[a]+"/"+labels[b]+" "+(first/second).toFixed(3)+"x  "+labels[b]+" faster in "+wins+"/"+rounds+" pairs");
    }
    if (baseline) {
      pair(baseReference,reference);
      pair("basePulmu","pulmu");
      if (compareCache) pair(baseReference,"basePulmu");
    }
    pair(reference,"pulmu");
  }
  if (godot) {
    report("Median navigation to EXE response end",r=>r.phases[0]);
    report("Median EXE response end to script request",r=>r.phases[1]);
    report("Median script request to exit",r=>r.phases[2]);
    if (values.split) {
      report("Median loop between file requests",r=>r.loop);
      report("Median final marker request to exit",r=>r.shutdown);
    }
  }
  report("Median total",r=>r.ms);
  if (samples) {
    const file = join(values["trace-dir"],"timings.json");
    writeFileSync(file,JSON.stringify({version:1,runtime:basename(runtime),baseline:baseline && basename(baseline),
      ...(compareCache && {compareCache:true}),
      workload:godot ? "godot" : values.dll ?? fixture ?? "sum",iterations:godot ? iterations : undefined,rounds,samples},null,2)+"\n");
  }
});
if (training) await writePulmuTraining(runtime,values["aot-profile"],training);
