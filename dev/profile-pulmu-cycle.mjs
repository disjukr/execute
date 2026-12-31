// SPDX-License-Identifier: MIT
// Run V8 diagnostics separately from timing. Input snapshots are only
// read by the cycle verifier. Logs are private and can include code.
import {spawnSync} from "node:child_process";
import {openSync,closeSync,mkdirSync,readFileSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {reportV8} from "./report-pulmu-v8.mjs";

const args=process.argv.slice(2);
const usage="node dev/profile-pulmu-cycle.mjs NEW_DIR --targets tier3,fixed,plane --ms 3000 -- "+
  "[--runtime DIR --lengths ... and other bench-pulmu-cycle options] RECORDING\n"+
  "For direct calls use --targets groupReturn_caller,groupValues_callee and --site BLOCK,CALLEE,RETURN after --\n"+
  "Set PULMU_TRACE_LOCALS=1 for executed local liveness in proof.json (checked replay only).";
if (args.includes("--help")) {
  console.log(usage);
} else {
  const [dir,target,names,duration,ms,split,...rest]=args;
  if (!dir || target!=="--targets" || !/^[A-Za-z0-9_]+(,[A-Za-z0-9_]+)*$/.test(names) ||
      duration!=="--ms" || !/^\d+$/.test(ms) || Number(ms)<50 || Number(ms)>60000 ||
      split!=="--" || !rest.length || process.arch!=="x64" ||
      rest.some(x=>/^--(profile-v8|v8-ms|warmup|rounds|repeats|out|native|save-wasm)(=|$)/.test(x)))
    throw Error(usage);
  const path=name=>resolve(dir,name);
  mkdirSync(dir);
  const fd=openSync(path("v8.txt"),"wx");
  const flags=["--prof","--prof-sampling-interval=1100","--no-logfile-per-isolate","--logfile="+path("profile.log")];
  try {
    const bench=rest.some(x=>/^--site(?:=|$)/.test(x))?"bench-pulmu-calls.mjs":"bench-pulmu-cycle.mjs";
    const run=spawnSync(process.execPath,[...flags,join(import.meta.dirname,bench),
      "--profile-v8",names,"--v8-ms",ms,"--rounds","0","--warmup","0",
      "--save-wasm",path("wasm"),"--out",path("proof.json"),...rest],{stdio:["ignore",fd,"inherit"],windowsHide:true});
    if (run.error) throw run.error;
    if (run.status!==0) throw Error("V8 profiling process failed");
  } finally {
    closeSync(fd);
  }
  const proof=JSON.parse(readFileSync(path("proof.json"),"utf8"));
  const report=await reportV8(dir,proof);
  writeFileSync(path("report.json"),JSON.stringify({...report,flags:flags.slice(0,-1),ms:Number(ms)},null,2)+"\n",{flag:"wx"});
  for (const {label,tiers,covered} of report.functions) console.log(label,tiers,covered);
}
