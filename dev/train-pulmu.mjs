// SPDX-License-Identifier: MIT
import { readFileSync, realpathSync } from "node:fs";
import { join } from "node:path";
import { parseArgs } from "node:util";
import { trainPulmu } from "../pulmu/tier3/profile/training.mjs";
import { acceptedPulmuTraining, mergePulmuTraining, savePulmuTraining } from "./pulmu-training.mjs";

const {values:{runtime,trace:traces=[],base,verified,out,help}} = parseArgs({options:{
  runtime:{type:"string"}, trace:{type:"string",multiple:true}, base:{type:"string"},
  verified:{type:"string"}, out:{type:"string"}, help:{type:"boolean"},
}});
if (help) {
  console.log("pnpm train:pulmu --runtime DIR --trace FILE [--trace FILE ...] [--base PROFILE] --out CANDIDATE\n"+
    "pnpm train:pulmu --runtime REBUILT_DIR --verified CANDIDATE --out PROFILE\n"+
    "Supply one final snapshot per launch. A base supplies previously verified hints for unobserved code.");
  process.exit(0);
}
if (!runtime || !out) throw Error("Supply --runtime and --out");
if (verified ? base || traces.length : !traces.length)
  throw Error("Choose --trace with optional --base, or --verified alone");

const read = path => JSON.parse(readFileSync(path));
const report = read(join(runtime,"tests/pulmu-libraries.json"));
const fetchAsset = name => new Response(readFileSync(join(runtime,"assets",name)));
const accepted = path => acceptedPulmuTraining(report,fetchAsset,read(path));
if (verified) {
  const result = await accepted(verified);
  savePulmuTraining(out,result,report.totals.verified);
} else {
  const keys = new Set(report.images.map(image => image.key));
  const seen = new Set(), rows = [];
  for (const path of traces) {
    const {session,entries} = read(path);
    if (!Array.isArray(entries)) throw Error("Expected a Pulmu execution trace in "+path);
    const id = session ?? realpathSync(path);
    if (seen.has(id)) throw Error("Duplicate trace or session in "+path);
    seen.add(id);
    for (const row of entries) {
      if (!row.training && !row.pageKey) continue;
      if (row.training && !keys.has(row.training.key)) throw Error("DLL image differs from --runtime in "+path);
      rows.push(row);
    }
  }
  if (!rows.length) throw Error("No DLL training observations in these traces");
  const fresh = await trainPulmu(report,fetchAsset,rows);
  if (!fresh.preferred?.length && !fresh.regions)
    throw Error("No DLL training observations matched the runtime");
  savePulmuTraining(out,base ? mergePulmuTraining(await accepted(base),fresh) : fresh,rows.length);
}
