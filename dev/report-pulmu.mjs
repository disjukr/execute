// SPDX-License-Identifier: MIT
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { pulmuPipeline } from "../lib/pulmu/compile.js";
import { replayPasses } from "./pulmu-passes.mjs";
import { pulmuCoverage } from "./pulmu-coverage.mjs";
import { pulmuTimings } from "./pulmu-timings.mjs";
import { windowsTestRuntime } from "./windows-test-runtime.mjs";

const {values} = parseArgs({options:{
  runtime:{type:"string"}, trace:{type:"string"}, since:{type:"string"}, dll:{type:"string"},
  functions:{type:"boolean"}, sort:{type:"string"}, limit:{type:"string"},
  passes:{type:"boolean"}, tier:{type:"string"}, rounds:{type:"string"},
  coverage:{type:"boolean"}, timings:{type:"boolean"}, json:{type:"boolean"}, help:{type:"boolean"},
}});
if (values.help) {
  console.log("pnpm report:pulmu [--runtime DIR | --trace pulmu.json [--since START] [--functions] [--sort KEY] [--limit N]] [--dll NAME] [--json]\n"+
    "Count AMD64 entries or summarize a trace by image. --functions groups by image, RVA and tier.\n"+
    "--since compares two pulmuSnapshot() files from the same session. Only active instances are counted.\n"+
    "Sort traces by workerMs (default), calls, misses, retired, aot or traces. --functions also has skipped and shortBudget.\n"+
    "Totals include all matching rows.\n"+
    "pnpm report:pulmu --timings --trace pulmu.json [--limit N] [--json]\n"+
    "Report sampled body and transition times per thread, tier and image, plus outlined memory moves.\n"+
    "pnpm report:pulmu --coverage --trace pulmu.json [--runtime DIR] [--dll NAME] [--limit N] [--json]\n"+
    "Measure actual pack use and list the hottest dynamically executed RVAs. The runtime adds static page and function data.\n"+
    "pnpm report:pulmu --passes [--tier tier1|tier2|aot] [--rounds N] [--dll NAME] [--runtime DIR] [--json]\n"+
    "Recompile standalone packed entries with one optional pass disabled at a time (default aot, 3 rounds).");
  process.exit(0);
}
if (values.timings && (!values.trace || values.coverage || values.functions || values.sort || values.dll || values.since))
  throw Error("--timings requires one complete --trace file");
if (values.coverage && (!values.trace || values.functions || values.sort))
  throw Error("--coverage needs --trace and ranks missed RVAs by retired instructions");
if (values.runtime && values.trace && !values.coverage) throw Error("Choose a test build or an execution trace");
if (values.since !== undefined && !values.trace) throw Error("--since requires a closing --trace snapshot");
if (values.trace && values.passes) throw Error("--passes requires a test build, not an execution trace");
if (!values.passes && (values.tier !== undefined || values.rounds !== undefined)) throw Error("--tier and --rounds require --passes");
const tier = values.tier ?? "aot", rounds = Number(values.rounds ?? 3);
if (values.passes) pulmuPipeline(tier);
if (!Number.isSafeInteger(rounds) || rounds < 1) throw Error("Expected a positive integer for --rounds");
if (!values.trace && (values.functions || values.sort !== undefined || values.limit !== undefined))
  throw Error("--functions, --sort and --limit require --trace");
const sort = values.sort ?? "workerMs";
if (!["workerMs","calls","misses","retired","aot","traces"].includes(sort) &&
    !(values.functions && ["skipped","shortBudget"].includes(sort))) throw Error("Unknown trace sort key "+sort);
const limit = values.limit === undefined ? undefined : Number(values.limit);
if (limit !== undefined && (!Number.isSafeInteger(limit) || limit <= 0)) throw Error("Expected a positive integer for --limit");
const matches = image => !values.dll || image.toLowerCase().includes(values.dll.toLowerCase());

function inventory({images}) {
  return images.filter(({name}) => matches(name)).map(({name,functions}) => {
    const count = predicate => functions.filter(predicate).length;
    const route = kind => count(f => f.route === kind);
    const aot = f => f.route === "packed" || f.route === "inline";
    return {
      image:name, entries:functions.length, aot:count(aot),
      interior:count(f => f.interior), interiorAot:count(f => f.interior && aot(f)),
      // This proves only that all statically visible exits are RETs.
      // Page, budget, code and data guards can still leave the module.
      retOnly:count(f => aot(f) && f.returns && !f.calls.length && !f.indirectCalls && !f.indirectJumps && !f.exits),
      linked:count(f => !!f.linked), resumed:count(f => !!f.linked?.continued),
      pgo:count(f => f.layout?.trained), sampled:count(f => f.layout && !f.layout.trained),
      preferred:count(f => f.preferred),
      direct:route("direct"), thin:route("thin"), idle:route("unexercised"), unsupported:route("unsupported"),
    };
  });
}

// Rows can move in the elapsed-time ranking, and a tier change can
// replace a translation at exactly the same PC. Use the per-thread
// instance number assigned before sorting, including for retired code.
function interval(start,end) {
  if (!start.session || start.session !== end.session || !Number.isFinite(start.capturedMs) ||
      !Number.isFinite(end.capturedMs) || start.capturedMs > end.capturedMs)
    throw Error("Expected ordered Pulmu snapshots from the same session");
  const key = row => {
    if (!row.thread || !Number.isSafeInteger(row.instance) || row.instance < 0)
      throw Error("Missing Pulmu translation identity");
    return row.thread+"#"+row.instance;
  };
  const previous = new Map(start.entries.map(row => [key(row),row]));
  const seen = new Set(), entries = [];
  if (previous.size !== start.entries.length) throw Error("Duplicate Pulmu translation");
  for (const row of end.entries) {
    const id = key(row), before = previous.get(id);
    if (seen.has(id)) throw Error("Duplicate Pulmu translation");
    seen.add(id);
    if (before && ["pc","rva","tier","image"].some(k => before[k] !== row[k]))
      throw Error("Pulmu translation changed identity");
    previous.delete(id);
    const delta = {...row,elapsed:row.elapsed-(before?.elapsed ?? 0)};
    if (!(delta.elapsed >= 0)) throw Error("Invalid Pulmu elapsed time");
    for (const field of ["calls","retired","traced","misses","skipped","shortBudget"]) {
      delta[field] = BigInt(row[field] ?? 0)-BigInt(before?.[field] ?? 0);
      if (delta[field] < 0n) throw Error("Pulmu counter decreased for "+field);
    }
    if (delta.calls || delta.misses || delta.skipped) entries.push(delta);
  }
  if (previous.size) throw Error("Missing Pulmu translation in closing snapshot");
  return {entries,stats:{retired:BigInt(end.stats.retired)-BigInt(start.stats.retired)},
    intervalMs:end.capturedMs-start.capturedMs};
}

function execution({entries}) {
  const groups = new Map();
  for (const row of entries) {
    const image = row.image || "(unknown)";
    if (!matches(image)) continue;
    const key = values.functions ? JSON.stringify([image,row.rva,row.tier]) : image;
    let group = groups.get(key);
    if (!group) {
      const identity = values.functions
        ? {image,rva:"0x"+row.rva.toString(16),tier:row.tier,instances:0,disk:0,
           ...(values.since === undefined && {longest:0n}),skipped:0n,shortBudget:0n}
        : {image,addresses:new Set()};
      group = {...identity,calls:0n,misses:0n,retired:0n,aot:0n,traces:0n,workerMs:0};
      groups.set(key,group);
    }
    if (values.functions) {
      ++group.instances;
      if (row.cache === "disk") ++group.disk;
      group.skipped += BigInt(row.skipped ?? 0);
      group.shortBudget += BigInt(row.shortBudget ?? 0);
      // A cumulative maximum cannot be subtracted.
      if (group.longest !== undefined) {
        const longest = BigInt(row.longest ?? 0);
        if (longest > group.longest) group.longest = longest;
      }
    } else group.addresses.add(row.rva);
    group.calls += BigInt(row.calls);
    group.misses += BigInt(row.misses);
    group.retired += BigInt(row.retired);
    group.traces += BigInt(row.traced);
    if (row.tier === "aot") group.aot += BigInt(row.retired)-BigInt(row.traced);
    group.workerMs += row.elapsed;
  }
  const rows = [...groups.values()].sort((a,b) => a[sort] === b[sort] ? 0 : a[sort] > b[sort] ? -1 : 1);
  return values.functions ? rows : rows.map(({image,addresses,...rest}) => ({image,entries:addresses.size,...rest}));
}

function printTable(rows,keys,decimals) {
  const table = [keys,...rows.map(row =>
    keys.map(key => key === decimals ? row[key].toFixed(2) : String(row[key] ?? "")))];
  const widths = keys.map((key,i) => table.reduce((width,row) => Math.max(width,row[i].length),key.length));
  for (const row of table)
    console.log(row.map((v,i) => i ? v.padStart(widths[i]) : v.padEnd(widths[i])).join("  "));
}

const runtime = values.trace ? undefined : values.runtime ?? windowsTestRuntime(false,undefined,process.stderr);
const path = values.trace ?? join(runtime,"tests/pulmu-libraries.json");
const read = path => JSON.parse(readFileSync(path));
const data = values.since === undefined ? read(path) : interval(read(values.since),read(path));
if (values.timings) {
  const result=pulmuTimings(data,limit);
  if (result.wakeSources.length || result.hostWaits.some(row => /^broker\/\d+$/.test(row.operation))) {
    // Keep the captured operation number even when reading a trace
    // produced by a different revision of the Windows runtime.
    const header = readFileSync(new URL("../lib/process/process-services.h",import.meta.url),"utf8");
    const names = new Map(Array.from(header.matchAll(/^    (RPC_[A-Z_0-9]+) = (\d+)/gm),
      ([,name,value]) => ["broker/"+value,name]));
    for (const row of [...result.hostWaits,...result.wakeSources]) {
      const service = names.get(row.operation);
      if (service) row.service = service;
      if (/^\d+\/\d+\/\d+$/.test(row.source)) {
        const [pid,tid,op] = row.source.split("/");
        row.waker = row.thread.split("/")[0]+"/"+pid+"/"+tid;
        row.signal = names.get("broker/"+op);
      }
    }
  }
  if (values.json) console.log(JSON.stringify(result));
  else {
    console.log("Sampled linked timings subtract the thread's clock cost. Small samples can be noisy.");
    if (result.generation.length) console.log("Compiler totals include superseded work. Each job counts once. Frame layout totals count static slots across generated modules.");
    if (result.generation.some(row => row.preparedModules))
      console.log("The browserMs total includes entrySetupMs for the initial call on the compiler worker.");
    if (result.profileCoverage.length) console.log("Profile coverage uses compiled blocks as the denominator. Weighted blocks matched a visit profile. Mixed blocks combine reads and writes under one check.");
    if (result.profileCoverage.some(row=>row.regionBlocks)) console.log("Region columns cover the subset compiled from multiple pages. Their percentages use only those blocks.");
    if (result.tier0.length) console.log("Tier 0 counts include cold starts, linked revisits and deoptimizations. General counts guest instructions retired through general handlers. Pending work is a share of Tier 0 retirement.");
    if (result.registers.length) console.log("Register traffic counts interpreter bank copies in 64-bit slots. Generated Tier 0 accesses the shared frame directly.");
    if (result.addressGuards.length) console.log("Address guards count nonblocking translation probes by permission. A hit can still fail a later generation check.");
    if (result.outlinedMoves.length) console.log("Move totals cover outlined helpers across tiers. Hit rates exclude splits and faults.");
    if (result.translations.length) console.log("Translations count entry from the dispatcher. Binary sizes exclude native code and unknown sizes.");
    if (result.dispatch.length) console.log("Dispatch groups functions by installed link count. Shares count calls at the first or busiest link of each function.");
    if (result.dispatch.some(row=>row.layoutCalls)) console.log("Frame reads at entry, writes at the common exit and Wasm local counts are weighted by calls with a known layout. Counts exclude path-specific accesses, stop and fault fields.");
    if (result.workers.some(row=>row.leaseAttempts)) console.log("Lease totals count attempted chains, instructions completed under exclusive access and releases that woke other workers.");
    if (result.warmup.length) console.log("Warmup counts retired instructions by prior block visits. Each lower bound runs to the next. Batches use the entry count. Pending work is separate.");
    if (result.hostWaits.length) console.log("Completed worker waits use elapsed time. They include broker round trips and exclude time spent reacquiring a mapping lease. Waits on different threads can overlap.");
    if (result.baselines.length) console.log("Baseline times run from worker submission and installation to first retired work per body. Pending means this CPU had other requests. Lookahead counts speculative successors. Cached and shared results have no new compiler charge.");
    if (result.wakeSources.length) console.log("Object service, pending and resume times use the broker clock. Wake sources attribute pending time to the signaling process, thread and operation or to a completion status.");
    if (result.retries.length) console.log("Retries count JIT exits to Tier 0, including faults. Eligible retries reached a repairable entry. Retry time excludes recompilation.");
    if (result.replay.length) console.log("Trip counts cover completed prepared self loops. Action samples omit multi-trip batches.");
    for (const [name,rows] of Object.entries(result)) if (rows.length) {
      console.log(name);
      console.table(rows.map(row=>Object.fromEntries(Object.entries(row).map(([key,value])=>
        [key,typeof value==="number" && !Number.isInteger(value) ? Number(value.toFixed(2)) : value]))));
    }
  }
  process.exit(0);
}
if (values.coverage) {
  const result=pulmuCoverage(data,{runtime:values.runtime,matches,limit});
  if (values.json) console.log(JSON.stringify(result,(_,v)=>typeof v==="bigint" ? String(v) : v));
  else {
    console.log("Standalone pack use among attributed JIT and AOT instructions. Excluded host instructions",
      String(result.host),"and unmapped instructions",String(result.unattributed));
    printTable([...result.rows,result.total],Object.keys(result.total),"percent");
    if (result.unserved.length) {
      console.log("Most instructions executed outside a pack by entry RVA");
      printTable(result.unserved,Object.keys(result.unserved[0]));
    }
  }
  process.exit(0);
}
if (values.passes) {
  const result = await replayPasses(runtime,data,matches,tier,rounds);
  if (values.json) console.log(JSON.stringify(result));
  else {
    console.log(tier,result.entries,"standalone packed entries,",result.excluded,"excluded,",rounds,"timed rounds.");
    console.log("Median compiler stage totals in ms. Changed counts different Wasm bodies before wasm-opt. No guest execution.");
    printTable(result.rows,Object.keys(result.rows[0]),"compilerMs");
    console.log("Default stages (ms)",Object.entries(result.stageMs).map(([name,ms]) => name+"="+ms.toFixed(2)).join(" "));
  }
  process.exit(0);
}
const matchesAll = values.trace ? execution(data) : inventory(data);
if (!matchesAll.length && !(data.intervalMs !== undefined && !data.entries.length && !values.dll))
  throw Error("No matching Pulmu entries");
const rows = matchesAll.slice(0,limit);
const total = rows.length ? {image:"Total"} :
  {image:"Total",...(values.functions ? {instances:0,disk:0,skipped:0n,shortBudget:0n} : {entries:0}),
    calls:0n,misses:0n,retired:0n,aot:0n,traces:0n,workerMs:0};
const keys = Object.keys(rows[0] ?? total);
for (const key of rows.length ? keys.slice(1) : []) {
  if (key === "rva" || key === "tier") continue;
  total[key] = matchesAll.map(row => row[key]).reduce(key === "longest" ? (a,b) => a > b ? a : b : (a,b) => a+b);
}
// Earlier runtimes could lose the last detailed snapshot when a peer
// stopped the process. Check the unfiltered totals even for --dll.
const gap = values.trace && data.stats?.retired !== undefined ?
  BigInt(data.stats.retired) - data.entries.reduce((n,e) => n + BigInt(e.retired),0n) : undefined;
// Files can be shared by different images. Always report the whole run.
const packs = data.stats?.packs;
if (values.json) {
  console.log(JSON.stringify({rows,total,unattributed:gap,packs,intervalMs:data.intervalMs},(_,v) => typeof v === "bigint" ? String(v) : v));
} else {
  console.log(values.trace
    ? "Executed Pulmu entries by image and RVA. Worker times can overlap. AOT and traces count retired instructions."
    : "AMD64 entry points, including private functions. AOT includes translated prefixes. Direct service gates are separate.");
  if (data.intervalMs !== undefined)
    console.log("Snapshots taken",data.intervalMs.toFixed(2),"ms apart. Each thread uses its most recent detailed report.");
  if (values.functions) console.log("Instances count active per-thread translations. Disk counts those from the persistent cache."+
    (data.intervalMs === undefined ? " Longest is a maximum." : ""));
  if (packs) console.log("Whole-run DLL reads",packs.files.length,"chunks including",packs.extra,"extra,",
    packs.compressed,"compressed bytes,",packs.size,"decoded bytes,",packs.elapsed.toFixed(2),"ms summed across reads.");
  if (rows.length < matchesAll.length) console.log("Showing",rows.length,"of",matchesAll.length,"matching rows. Totals cover all matches.");
  printTable([...rows,total],keys,"workerMs");
  if (gap) console.warn("Incomplete trace. Thread totals differ from the detailed rows by",String(gap),"instructions.");
}
