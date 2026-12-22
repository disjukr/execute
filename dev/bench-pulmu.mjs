// SPDX-License-Identifier: GPL-2.0-or-later
import assert from "node:assert/strict";
import { existsSync, realpathSync } from "node:fs";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { fixtureServer, withDesktopBrowser } from "../lib/tests/desktop-browser.mjs";
import { appServer } from "./windows-apps.mjs";
import { godotInputs } from "./windows-godot.mjs";
import { windowsTestRuntime } from "./windows-test-runtime.mjs";

const {values} = parseArgs({options:{
  godot:{type:"boolean"}, exe:{type:"string"}, runtime:{type:"string"},
  rebuild:{type:"boolean"}, rounds:{type:"string"}, help:{type:"boolean"},
}});
if (values.help) {
  console.log("pnpm bench:pulmu [--godot [--exe PATH]] [--rounds N] [--runtime DIR | --rebuild]\n"+
    "Compare warmed AMD64 launches in a temporary headless Chrome profile. Default 5 pairs.");
  process.exit(0);
}
if (values.exe && !values.godot) throw Error("--exe requires --godot");
if (values.rebuild && values.runtime) throw Error("Choose --runtime or --rebuild");
const rounds = Number(values.rounds ?? 5);
if (!Number.isSafeInteger(rounds) || rounds <= 0) throw Error("Expected a positive number of rounds");
const runtime = realpathSync(values.runtime ?? windowsTestRuntime(values.rebuild));
const godot = values.godot;
if (!existsSync(join(runtime,"assets/pulmu.wasm")) || !existsSync(join(runtime,"tests/pulmu.html")))
  throw Error("Build the current runtime with --with-tests");

function godotPage(pulmu) {
  // Supply only the local executable and two in-memory files. Run through
  // the normal isolated desktop with a fresh writable drive on every load.
  const data = godotInputs({manager:true, exe:values.exe});
  const {manifest} = data;
  manifest.pulmu = pulmu;
  manifest.shortcuts[0].args = ["--headless","--path","C:\\Project","--script","res://check.gd"];
  for (const [path,text] of [
    ["project.godot",'config_version=5\n[application]\nconfig/name="Pulmu"\n'],
    ["check.gd",[
      "extends SceneTree","func _initialize():","    var sum: int = 0",
      "    for i in range(50000):","        sum += i",
      "    quit(42 if sum == 1249975000 else 37)","",
    ].join("\n")],
  ]) {
    const bytes = Buffer.from(text);
    manifest.files.push({path:"C:\\Project\\"+path,size:bytes.length});
    data.inputs.push(bytes);
  }
  return appServer(runtime,data);
}

const fixtures = godot ? null : fixtureServer(runtime);
const pages = godot ? {jit:godotPage(false),pulmu:godotPage(true)} : {
  jit:{server:fixtures,entry:"/tests/pulmu.html?jit"},
  pulmu:{server:fixtures,entry:"/tests/pulmu.html?warm"},
};
const servers = [...new Set(Object.values(pages).map(p => p.server))];
const median = values => {
  const xs = [...values].sort((a,b) => a-b);
  return (xs[(xs.length-1)>>1]+xs[xs.length>>1])/2;
};
const ms = v => v.toFixed(2) + " ms";
console.log(godot ? "Godot Win64, navigation to checked GDScript exit (includes local file loading)"
  : "AMD64 register sum, 32,000,000 iterations, process-group start to checked exit (assets loaded)");
await withDesktopBrowser(servers, async ({call,evaluate,until}) => {
  async function run(name, trace = false) {
    // Consecutive samples may use the same URL. Force a new document,
    // including when switching between tracing and timed runs.
    await call("Page.navigate",{url:"about:blank"});
    await until(() => evaluate("location.href === 'about:blank'"));
    const {server,entry} = pages[name];
    const url = "http://127.0.0.1:"+server.address().port+entry+
      (godot ? (trace ? "#trace-pulmu" : "") : (trace ? "" : "#quiet"));
    await call("Page.navigate",{url});
    const result = await until(() => evaluate('('+(() => {
      const out = document.querySelector("output");
      if (!out) return null;
      const data = out.dataset;
      if (data.error || data.exitCode !== undefined)
        return {code:data.exitCode, error:data.error, ms:Number(data.elapsed), stats:window.pulmuStats?.()};
      if (out.id !== "status" || out.textContent === "Running") return null;
      return {code:out.textContent.replace(/^Exit code /,""), ms:Number(data.elapsed), stats:{
        retired:data.retired, charged:data.charged, learned:data.profiled === "yes",
        startup:{ready:Number(data.ready ?? 0),pending:Number(data.pending ?? 0)},
        reasons:{profile:data.compiled?.split(",").filter(s=>s==="profile").length},
      }};
    }).toString()+')()'),godot ? 3600 : 300);
    if (result.error) throw Error(result.error);
    assert.equal(result.code, "42", name+" guest failed, got "+result.code);
    assert.ok(result.ms > 0 && Number.isFinite(result.ms));
    if (trace) {
      const stats = result.stats;
      assert.ok(Number(stats?.retired)>0 && Number(stats.charged)>=Number(stats.retired),
        "No verified Pulmu execution. Check that the runtime matches this checkout.");
      console.log("  Pulmu "+stats.retired+" / "+stats.charged+" charged instructions ("+
        (100*Number(stats.retired)/Number(stats.charged)).toFixed(1)+"%), "+
        (stats.reasons.profile ?? 0)+" from profile, startup "+(stats.startup?.ready ?? 0)+
        " ready + "+(stats.startup?.pending ?? 0)+" pending");
    }
    return result;
  }
  // Verify selection and execution separately so per-slice telemetry
  // cannot inflate the measured cost of one CPU tier.
  console.log("Unmeasured warm-up and profile verification");
  await run("jit");
  const cold = await run("pulmu",true);
  assert.ok(cold.stats.learned, "No launch profile written");
  const warm = await run("pulmu",true);
  assert.ok(warm.stats.reasons.profile > 0, "No profile-guided compilation");
  const times = {jit:[],pulmu:[]};
  for (let round=0; round<rounds; ++round) {
    for (const name of round % 2 ? ["pulmu","jit"] : ["jit","pulmu"])
      times[name].push((await run(name)).ms);
    console.log("  "+(round+1)+"  JIT "+ms(times.jit.at(-1))+"  Pulmu "+ms(times.pulmu.at(-1)));
  }
  const jit = median(times.jit), pulmu = median(times.pulmu);
  console.log("Median  JIT "+ms(jit)+"  Pulmu "+ms(pulmu)+"  JIT/Pulmu "+(jit/pulmu).toFixed(3)+"x");
});
