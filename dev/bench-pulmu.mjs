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
    "Compare Tier 1 with automatic Tier 2 promotion in isolated origins. Both can use DLL packs. Default 5 pairs, 50000 GDScript iterations.\n"+
    "Use --compare-cache for fresh and trained profiles with promotion enabled on both origins.\n"+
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
const runtime = realpathSync(values.runtime ?? windowsTestRuntime(values.rebuild));
const godot = values.godot;
for (const dir of [runtime,baseline].filter(Boolean)) {
  for (const file of ["assets/process.wasm","assets/pulmu-compiler-worker.js","process-group.js"])
    if (!existsSync(join(dir,file))) throw Error("Missing "+file+" in "+dir);
}
if (!existsSync(join(runtime,"tests/pulmu.html"))) throw Error("Build the runtime with --with-tests");
if (fixture && !existsSync(join(runtime,"tests/pulmu-"+fixture+".exe")))
  throw Error("Rebuild the runtime to include the requested fixture");

function godotPage(dir,tier2) {
  // Supply only the local executable and in-memory project files. Run through
  // the normal isolated desktop with a fresh writable drive on every load.
  const data = godotInputs({manager:true, exe:values.exe});
  const {manifest} = data;
  manifest.tier2 = tier2;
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
const reference = compareCache ? "fresh" : "tier1";
const baseReference = compareCache ? "baseFresh" : "baseTier1";

// Separate origins keep Tier 2 bodies from a prior run out of the
// baseline. Only the fixtures are shared between builds.
function target(dir,tier2) {
  if (godot) return godotPage(dir,tier2);
  const tests = fixtureServer(runtime);
  const assets = dir === runtime ? tests : fixtureServer(dir);
  const server = dir === runtime ? tests : createServer((req,res) =>
    (req.url.startsWith("/tests/") ? tests : assets).emit("request",req,res));
  const entry = "/tests/pulmu.html?" + (fixture ? fixture+"&" : "") + (tier2 ? "auto" : "no-tier2");
  return {server,entry};
}
const pages = {[reference]:target(runtime,!!compareCache),auto:target(runtime,true)};
if (baseline) {
  console.log("Current runtime",runtime);
  pages[baseReference] = target(baseline,!!compareCache);
  pages.baseAuto = target(baseline,true);
}
const labels = {tier1:"Tier 1",auto:"Auto",baseTier1:"Previous Tier 1",baseAuto:"Previous auto",
  fresh:"Fresh",baseFresh:"Previous fresh"};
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
      return {code:out.textContent.replace(/^Exit code /,""), ms:Number(data.elapsed), stats:window.pulmuStats?.()};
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
      const {pool,execution} = stats;
      const aot = BigInt(stats.precompiledRetired), optimized = BigInt(stats.tier2Retired);
      const baseline = BigInt(stats.retired)-optimized-aot;
      assert.ok(baseline>=0n && aot>=0n && optimized>=0n);
      if (name==="tier1" || name==="baseTier1") {
        assert.equal(optimized,0n,"Unexpected Tier 2 execution");
        assert.equal(pool.promotions,0,"Unexpected promotion job");
      }
      if (name==="fresh" || name==="baseFresh")
        assert.equal(pool.restored,0,"Found cached code after clearing storage");
      assert.equal(pool.failed,0,name+" failed to compile a page");
      console.log("  "+labels[name]+"   "+stats.charged+" charged, "+baseline+" Tier 1, "+
        optimized+" Tier 2, "+aot+" precompiled, "+pool.built+" built, "+pool.restored+" restored");
      if (values.detail)
        console.log("    CPU",ms(execution.cpuMs),"services",ms(execution.serviceMs),
          "install",ms(execution.installMs),"misses",stats.misses,"below budget",stats.shortBudget);
      if (values.dll==="heap" || values.dll==="alloc")
        assert.ok(Number(stats.builtinCalls)>0,"No verified heap gate calls");
      const expected = {crt:"ucrtbase.dll",pack:"ucrtbase.dll",math:"ucrtbase.dll",
        link:"kernelbase.dll",branch:"shlwapi.dll"}[values.dll];
      const save = snapshot && values["trace-dir"];
      if (save || values.detail || training || expected || values.pages || values.guards || values.hot) {
        const frame = await evaluate("window.pulmuSnapshot()");
        const rows = frame.entries;
        assert.ok(rows.length && frame.threads?.length,"Missing detailed Pulmu diagnostics");
        if (save) {
          mkdirSync(save,{recursive:true});
          const file = join(save,snapshot+".json");
          writeFileSync(file,JSON.stringify(frame)+"\n");
          console.log("    Saved",file);
        }
        if (training && name==="auto") training.push(...rows);
        if (expected) assert.ok(rows.some(r=>r.tier==="aot" && r.image===expected && BigInt(r.retired)>0n),
          "No precompiled DLL execution in "+expected);
        if (values.hot && snapshot==="warm")
          assert.ok(rows.some(r=>r.cache==="disk" && BigInt(r.retired)>0n),"No cached module executed");
        if (values.guards && snapshot==="warm") {
          // The same load reads 17 across two pages, then 42 on one page.
          // A direct split access need not leave the compiled loop.
          const split = frame.threads.reduce((n,t)=>n+(t.transfers?.split ?? 0),0);
          assert.equal(split,1000000,"Unexpected split load count");
          assert.equal(BigInt(stats.charged),18000008n);
          const retired = rows.filter(r=>r.image==="pulmu-guards.exe")
            .reduce((n,r)=>n+BigInt(r.retired),0n);
          assert.ok(retired>9000010n,"Compiled execution did not span both halves of the loop");
        }
        if (values.pages) {
          const crossing = rows.filter(r => r.image === "pulmu-pages.exe" && (r.rva & 4095) === 4088);
          assert.ok(crossing.some(r => Number(r.longest) >= 7 && Number(r.retired) > 0),
            "Expected the full comparison to execute across the page boundary");
        }
        if (values.detail) {
          console.log("    Sampled ms  image+RVA  tier/source  calls  retired  misses  longest");
          for (const {elapsed,image,rva,tier,cache,calls,retired,misses,longest} of rows.slice(0,20))
            console.log("    "+elapsed.toFixed(2).padStart(8)+"  "+(image || "?")+"+0x"+rva.toString(16)+
              "  "+tier+"/"+(cache ?? "fresh")+"  "+[calls,retired,misses,longest].join("  "));
        }
      }
    }
    return result;
  }

  console.log("Unmeasured warm-up and profile verification");
  await run(reference,true);
  const cold = await run("auto",true,"cold");
  const warm = await run("auto",true,"warm");
  if (values.hot) {
    assert.ok(cold.stats.pool.promotions>0 && BigInt(cold.stats.tier2Retired)>0n,"No live Tier 2 promotion");
    assert.ok(warm.stats.pool.restored>0 && BigInt(warm.stats.tier2Retired)>0n,"No Tier 2 reuse");
  }
  if (baseline) {
    console.log("Warming baseline",baseline);
    await run(baseReference,true);
    await run("baseAuto",true);
    await run("baseAuto",true);
  }
  if (compareCache) {
    console.log("Checking a second origin reset before measuring fresh launches");
    for (const name of baseline ? ["baseFresh","fresh"] : ["fresh"]) await run(name,true);
  }
  const names = baseline ? [baseReference,reference,"baseAuto","auto"] : [reference,"auto"];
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
      pair("baseAuto","auto");
      if (compareCache) pair(baseReference,"baseAuto");
    }
    pair(reference,"auto");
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
