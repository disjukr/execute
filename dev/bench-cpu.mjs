// SPDX-License-Identifier: MIT
// Both application benchmarks must use the same execution policy and
// identity for each runtime. Overrides only affect assets in this run.
import {createHash} from "node:crypto";
import {existsSync,readFileSync,realpathSync} from "node:fs";
import {join} from "node:path";
import {studyModes} from "./pulmu-reuse.mjs";
import {tier1Assets} from "./pulmu-live.mjs";
import {pulmuCallPolicies} from "../pulmu/tier3/specialize/function-options.mjs";

const callModes=new Map([["auto-call","call"],["auto-return","return"],["auto-values","values"],["auto-share","values"]]);
callModes.set("auto-priced-call","call");
callModes.set("auto-priced-return","return");
callModes.set("auto-priced-return-share","return");
callModes.set("auto-indirect-share","adaptive");
callModes.set("auto-indirect-share-no-cfg","adaptive");
for(const policy of pulmuCallPolicies.slice(4)) {
  callModes.set("auto-"+policy,policy);
  callModes.set("auto-"+policy+"-share",policy);
}
export const cpuModes=["tier0","sync","module","worker","cfg","loop","paths","auto","auto-no-cfg","promote","aot","full","desktop","profile","profile-aot",...callModes.keys(),...studyModes];

// Rotate a balanced Latin square. For an odd number of engines the
// reversed second square balances immediate predecessor effects.
export function launchOrder(engines,round) {
  const n=engines.length;
  const order=engines.map((_,i)=>engines[(round+(i%2 ? (i+1)/2 : n-i/2))%n]);
  return n%2 && Math.floor(round/n)%2 ? order.reverse() : order;
}

export function graphPolicy(mode) {
  if (mode==="cfg") return true;
  if (mode.endsWith("-no-cfg")) return false;
}

export function promotionPolicy(mode) {
  // Exercise the default of the tested runtime, including its DLL packs.
  if (mode==="desktop") return undefined;
  if (callModes.has(mode) || mode==="auto-no-cfg") return "auto";
  if (mode==="loop" || mode==="paths" || mode==="auto") return mode;
  return ["promote","full","profile","profile-aot",...studyModes].includes(mode);
}

export function parseEngine(spec) {
  const parts=/^([a-zA-Z0-9_-]+)=([a-z0-9-]+)(?:@([1-9]\d*))?=(.+)$/.exec(spec);
  if (!parts || !cpuModes.includes(parts[2])) throw Error("Expected --engine NAME=MODE=DIR");
  const [,label,mode,limit,path]=parts;
  const maxWorkers=limit && Number(limit);
  if (limit && (!Number.isSafeInteger(maxWorkers) || !["worker","cfg","loop","paths","auto","auto-no-cfg","promote","aot","full","desktop","profile","profile-aot",...callModes.keys()].includes(mode)))
    throw Error("Invalid compiler worker limit");
  return {label,mode,maxWorkers,path};
}

// Keep IndexedDB history and asynchronous promotion active, but never
// restore or persist compiled bodies during a profile comparison.
export function profileCompiler(source) {
  const ack="const ack=resolvePulmuInput(windows,data);";
  if (source.split(ack).length!==2 || !source.includes("data.disk && await restorePulmuPage") ||
      !source.includes("data.disk && result.wasm"))
    throw Error("Runtime lacks separate executable profiles and compiled pages");
  return source.replace(ack,ack+"\n    delete data.disk;");
}

// A live-CPU overlay invalidates old packs. Refuse an AOT comparison
// with such a build, even if its original manifest is still in the file.
export function replayWorker(source) {
  const tables=[...source.toString().matchAll(/^const pulmuManifest = (.+);$/gm)];
  if (tables.length!==1 || source.includes("delete pulmuManifest.pages;") ||
      !Object.values(JSON.parse(tables[0][1]).pages??{}).some(rows=>rows.length))
    throw Error("profile-aot requires an enabled Pulmu CPU pack");
  return source;
}

function compilerCap(source,maxWorkers) {
  if (!maxWorkers) return source;
  const target="onJob:tracePool});";
  if (!source.includes("Math.min(maxWorkers, available,") || source.toString().split(target).length!==2)
    throw Error("Runtime lacks a configurable compiler pool");
  return Buffer.from(source.toString().replace(target,"maxWorkers:"+maxWorkers+", "+target));
}

export function prepareEngine(spec) {
  const {label,mode,maxWorkers,path}=parseEngine(spec),root=realpathSync(path);
  const file=name=>join(root,"assets",name);
  const override=mode==="aot" || mode==="full" || mode==="desktop" ? new Map() : tier1Assets(root,{},undefined,{
    tier0:mode==="tier0","tier1-mode":["sync","module","worker"].includes(mode) ? mode : undefined,
  });
  // Both study modes learn with the very same packs disabled. The
  // browser keeps that origin's history through the next navigation.
  // Vary only the call policy or caller sharing. The compiler worker, runtime,
  // executable and promotion policy are identical to auto. Include the
  // actual option in the digest so mixed runs are never pooled.
  let ordinaryProcess;
  if (callModes.has(mode)) {
    const fileName="process-worker.js";
    ordinaryProcess=override.get(fileName)??readFileSync(file(fileName));
    const src=ordinaryProcess.toString();
    const entry="const jit = {";
    if (src.split(entry).length!==2 || !readFileSync(file("run.js"),"utf8").includes("options.jit?.directCalls"))
      throw Error("Runtime lacks direct-call experiments");
    const share=mode.replace(/-no-cfg$/,"").endsWith("-share");
    if (share && !readFileSync(file("run.js"),"utf8").includes("options.jit?.shareCallers"))
      throw Error("Runtime lacks shared direct-call entries");
    const priced=mode.startsWith("auto-priced-");
    if (priced && !readFileSync(file("run.js"),"utf8").includes("options.jit?.priceCalls"))
      throw Error("Runtime lacks call admission controls");
    const indirect=mode.startsWith("auto-indirect-");
    if (indirect && !readFileSync(file("run.js"),"utf8").includes("options.jit?.indirectCalls"))
      throw Error("Runtime lacks guarded indirect calls");
    const experiment=" directCalls:"+JSON.stringify(callModes.get(mode))+"," +
      (indirect?" indirectCalls:true,":"")+
      (priced?" priceCalls:true,":"")+(share?" shareCallers:true,":"");
    override.set(fileName,Buffer.from(src.replace(entry,entry+experiment)));
  }
  const name="server-worker.js";
  if (maxWorkers) override.set(name,compilerCap(override.get(name)??readFileSync(file(name)),maxWorkers));
  if (mode==="profile" || mode==="profile-aot") {
    const worker="pulmu-compiler-worker.js";
    const source=override.get(worker)??readFileSync(file(worker));
    override.set(worker,Buffer.from(profileCompiler(source.toString())));
  }
  const replay=mode==="profile-aot" ? compilerCap(replayWorker(readFileSync(file(name))),maxWorkers) : undefined;
  const hash=createHash("sha256");
  const control=ordinaryProcess && createHash("sha256");
  function include(name,bytes) {
    hash.update(name).update(bytes);
    control?.update(name).update(name==="process-worker.js"?ordinaryProcess:bytes);
  }
  for (const name of ["process.wasm","server-worker.js","process-worker.js","process-services.js","threads.js",
    "run.js","pulmu-compiler-worker.js","d3d9-broker.js","i386-d3d9.dll","i386-openal32.dll"]) {
    if (override.has(name) || existsSync(file(name))) include(name,override.get(name)??readFileSync(file(name)));
  }
  // Vite puts the content hashes of each page's desktop and audio
  // modules into its script and preload URLs.
  for (const page of ["tests/graphics-target.html","tests/windows-apps.html"]) {
    const path=join(root,page);
    if (existsSync(path)) include(page,readFileSync(path));
  }
  const trainingSha256=hash.copy().digest("hex");
  if (replay) hash.update("replay").update(replay);
  return {root,override,replay,trainingSha256,config:{label,mode,maxWorkers,sha256:hash.digest("hex"),
    ...(control && {autoSha256:control.digest("hex")})}};
}
