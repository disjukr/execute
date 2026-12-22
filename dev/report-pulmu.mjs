// SPDX-License-Identifier: GPL-2.0-or-later
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { pulmuPipeline } from "../lib/pulmu/compile.js";
import { replayPasses } from "./pulmu-passes.mjs";
import { windowsTestRuntime } from "./windows-test-runtime.mjs";

const {values} = parseArgs({options:{
  runtime:{type:"string"}, trace:{type:"string"}, dll:{type:"string"},
  functions:{type:"boolean"}, sort:{type:"string"}, limit:{type:"string"},
  passes:{type:"boolean"}, tier:{type:"string"}, rounds:{type:"string"},
  json:{type:"boolean"}, help:{type:"boolean"},
}});
if (values.help) {
  console.log("pnpm report:pulmu [--runtime DIR | --trace pulmu.json [--functions] [--sort KEY] [--limit N]] [--dll NAME] [--json]\n"+
    "Count AMD64 entries or summarize a trace by image. --functions groups by image, RVA and tier.\n"+
    "Sort traces by workerMs (default), calls, misses, retired, aot or traces. --functions also has skipped and shortBudget.\n"+
    "Totals include all matching rows.\n"+
    "pnpm report:pulmu --passes [--tier tier1|tier2|aot] [--rounds N] [--dll NAME] [--runtime DIR] [--json]\n"+
    "Recompile standalone packed entries with one optional pass disabled at a time (default aot, 3 rounds).");
  process.exit(0);
}
if (values.runtime && values.trace) throw Error("Choose a test build or an execution trace");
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

function execution({entries}) {
  const groups = new Map();
  for (const row of entries) {
    const image = row.image || "(unknown)";
    if (!matches(image)) continue;
    const key = values.functions ? JSON.stringify([image,row.rva,row.tier]) : image;
    let group = groups.get(key);
    if (!group) {
      const identity = values.functions
        ? {image,rva:"0x"+row.rva.toString(16),tier:row.tier,instances:0,disk:0,longest:0n,skipped:0n,shortBudget:0n}
        : {image,addresses:new Set()};
      group = {...identity,calls:0n,misses:0n,retired:0n,aot:0n,traces:0n,workerMs:0};
      groups.set(key,group);
    }
    if (values.functions) {
      ++group.instances;
      if (row.cache === "disk") ++group.disk;
      group.skipped += BigInt(row.skipped ?? 0);
      group.shortBudget += BigInt(row.shortBudget ?? 0);
      const longest = BigInt(row.longest ?? 0);
      if (longest > group.longest) group.longest = longest;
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
const data = JSON.parse(readFileSync(path));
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
if (!matchesAll.length) throw Error("No matching Pulmu entries");
const rows = matchesAll.slice(0,limit);
const keys = Object.keys(rows[0]);
const total = {image:"Total"};
for (const key of keys.slice(1)) {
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
  console.log(JSON.stringify({rows,total,unattributed:gap,packs},(_,v) => typeof v === "bigint" ? String(v) : v));
} else {
  console.log(values.trace
    ? "Executed Pulmu entries by image and RVA. Worker times can overlap. AOT and traces count retired instructions."
    : "AMD64 entry points, including private functions. AOT includes translated prefixes. Direct service gates are separate.");
  if (values.functions) console.log("Instances count per-thread translations. Disk counts those from the persistent cache. Longest is a maximum.");
  if (packs) console.log("Whole-run DLL reads",packs.files.length,"chunks including",packs.extra,"extra,",
    packs.compressed,"compressed bytes,",packs.size,"decoded bytes,",packs.elapsed.toFixed(2),"ms summed across reads.");
  if (rows.length < matchesAll.length) console.log("Showing",rows.length,"of",matchesAll.length,"matching rows. Totals cover all matches.");
  printTable([...rows,total],keys,"workerMs");
  if (gap) console.warn("Incomplete trace. Thread totals differ from the detailed rows by",String(gap),"instructions.");
}
