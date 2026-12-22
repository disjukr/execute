// SPDX-License-Identifier: GPL-2.0-or-later
import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { trainPulmu } from "../lib/pulmu/training.js";

export async function writePulmuTraining(runtime, path, rows) {
  const report = JSON.parse(readFileSync(join(runtime,"tests/pulmu-libraries.json")));
  const result = await trainPulmu(report, name => new Response(readFileSync(join(runtime,"assets",name))), rows);
  writeFileSync(path, JSON.stringify(result,null,2)+"\n");
  const regions = Object.values(result.regions ?? {}).reduce((n,sites) => n+sites.length,0);
  console.log("AOT training",rows.filter(r => r.training).length,"entries,",Object.keys(result.layouts).length,
    "layout hints,",regions,"interior entries,",result.preferred?.length ?? 0,"pack preferences");
}
