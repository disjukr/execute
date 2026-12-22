// SPDX-License-Identifier: GPL-2.0-or-later
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { windowsTestRuntime } from "./windows-test-runtime.mjs";

const {values} = parseArgs({options:{
  runtime:{type:"string"}, trace:{type:"string"}, dll:{type:"string"},
  json:{type:"boolean"}, help:{type:"boolean"},
}});
if (values.help) {
  console.log("pnpm report:pulmu [--runtime DIR | --trace pulmu.json] [--dll NAME] [--json]\n"+
    "Count AMD64 entry points in a test build or summarize a traced run by image.");
  process.exit(0);
}
if (values.runtime && values.trace) throw Error("Choose a test build or an execution trace");
const matches = image => !values.dll || image.toLowerCase().includes(values.dll.toLowerCase());

function inventory({images}) {
  return images.filter(({name}) => matches(name)).map(({name,functions}) => {
    const count = predicate => functions.filter(predicate).length;
    const route = kind => count(f => f.route === kind);
    const aot = f => f.route === "packed" || f.route === "inline";
    return {
      image:name, entries:functions.length, aot:count(aot),
      // This proves only that all statically visible exits are RETs.
      // Page, budget, code and data guards can still leave the module.
      retOnly:count(f => aot(f) && f.returns && !f.calls.length && !f.indirectCalls && !f.indirectJumps && !f.exits),
      linked:count(f => !!f.linked), resumed:count(f => !!f.linked?.continued),
      pgo:count(f => f.layout?.trained), sampled:count(f => f.layout && !f.layout.trained),
      direct:route("direct"), thin:route("thin"), idle:route("unexercised"), unsupported:route("unsupported"),
    };
  });
}

function execution({entries}) {
  const byImage = new Map();
  for (const row of entries) {
    const image = row.image || "(unknown)";
    if (!matches(image)) continue;
    let group = byImage.get(image);
    if (!group) {
      group = {image,addresses:new Set(),calls:0n,misses:0n,retired:0n,aot:0n,traces:0n,workerMs:0};
      byImage.set(image,group);
    }
    group.addresses.add(row.rva);
    group.calls += BigInt(row.calls);
    group.misses += BigInt(row.misses);
    group.retired += BigInt(row.retired);
    group.traces += BigInt(row.traced);
    if (row.tier === "aot") group.aot += BigInt(row.retired)-BigInt(row.traced);
    group.workerMs += row.elapsed;
  }
  return [...byImage.values()].sort((a,b) => b.workerMs-a.workerMs).map(({image,addresses,...rest}) =>
    ({image,entries:addresses.size,...rest}));
}

const path = values.trace ?? join(values.runtime ?? windowsTestRuntime(false,undefined,process.stderr),"tests/pulmu-libraries.json");
const data = JSON.parse(readFileSync(path));
const rows = values.trace ? execution(data) : inventory(data);
if (!rows.length) throw Error("No matching Pulmu entries");
const keys = Object.keys(rows[0]);
const total = {image:"Total"};
for (const key of keys.slice(1))
  total[key] = rows.map(row => row[key]).reduce((a,b) => a+b);
// Earlier runtimes could lose the last detailed snapshot when a peer
// stopped the process. Check the unfiltered totals even for --dll.
const gap = values.trace && data.stats?.retired !== undefined ?
  BigInt(data.stats.retired) - data.entries.reduce((n,e) => n + BigInt(e.retired),0n) : undefined;
if (values.json) {
  console.log(JSON.stringify({rows,total,unattributed:gap},(_,v) => typeof v === "bigint" ? String(v) : v));
} else {
  const table = [keys,...[...rows,total].map(row =>
    keys.map(key => key === "workerMs" ? row[key].toFixed(2) : String(row[key])))];
  const widths = keys.map((_,i) => Math.max(...table.map(row => row[i].length)));
  console.log(values.trace
    ? "Executed Pulmu entries by image and RVA. Worker times can overlap. AOT and traces count retired instructions."
    : "AMD64 entry points, including private functions. AOT includes translated prefixes. Direct service gates are separate.");
  for (const row of table)
    console.log(row.map((v,i) => i ? v.padStart(widths[i]) : v.padEnd(widths[i])).join("  "));
  if (gap) console.warn("Incomplete trace. Thread totals differ from the detailed rows by",String(gap),"instructions.");
}
