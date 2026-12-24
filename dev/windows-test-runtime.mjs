// SPDX-License-Identifier: MIT
import {execFileSync} from "node:child_process";
import {createHash} from "node:crypto";
import {existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, renameSync, writeFileSync} from "node:fs";
import {basename, join, resolve} from "node:path";
import {parseArgs} from "node:util";

// Leave the choice to the runtime by default, just like ExecuteDesktop.
// Keep --pulmu for scripts that explicitly enable it on older runtimes.
export function parseWindowsTestArgs(options,args) {
  const {values}=parseArgs({args,options:{
    ...options,runtime:{type:"string"},"pulmu-cpu":{type:"boolean"},port:{type:"string"},rebuild:{type:"boolean"},help:{type:"boolean"},
    pulmu:{type:"boolean"},"no-pulmu":{type:"boolean"},"trace-pulmu":{type:"boolean"},
  }});
  if (values.runtime!==undefined && (values.rebuild || values["pulmu-cpu"]))
    throw Error("Choose --runtime or a local build with --rebuild / --pulmu-cpu.");
  const mode=values["tier1-mode"];
  if (mode!==undefined) {
    if (!["sync","module","worker"].includes(mode)) throw Error("Expected --tier1-mode sync, module or worker.");
    if (values.tier0 || values.interpreter || values.pulmu)
      throw Error("--tier1-mode selects the baseline JIT. Omit --tier0, --interpreter and --pulmu.");
    values.tier1=true;
    if (values.runtime===undefined) values["pulmu-cpu"]=true;
  }
  if (values.tier0 && (values.tier1 || values.interpreter || values.pulmu))
    throw Error("Choose --tier0, --tier1, --interpreter or --pulmu.");
  if ((values["live-cpu"] || values.tier0) && values.runtime===undefined) values["pulmu-cpu"]=true;
  if (values["no-pulmu"]) {
    if (values.pulmu) throw Error("Choose --pulmu or --no-pulmu.");
    values.pulmu=false;
  }
  return values;
}

export function windowsTestUrl(server,entry,values) {
  return "http://127.0.0.1:"+server.address().port+entry+(values["trace-pulmu"] ? "#trace-pulmu" : "");
}

// A fixed loopback origin lets a browser reuse a Pulmu profile across
// launcher restarts. Do not pass a string to listen(), which accepts pipes.
export function windowsTestPort(value) {
  if (value===undefined) return 0;
  if (!/^[0-9]+$/.test(value) || Number(value)<1 || Number(value)>65535)
    throw Error("Expected a TCP port from 1 through 65535 for --port");
  return Number(value);
}

// Both local launchers use the same --with-tests build. Include edits and
// untracked source files, but never the output trees or installed programs.
function sourceKeys(root,cpu) {
  const git=(...args)=>execFileSync("git",args,{cwd:root,encoding:"utf8",windowsHide:true});
  const hash=createHash("sha256");
  hash.update(git("ls-files","--stage","-z","--","vendor/wine","vendor/unkernel","vendor/freetype"));
  const host=cpu && hash.copy();
  // lib/build.js also copies notices from the repository root.
  const inputs=git("ls-files","--cached","--others","--exclude-standard","-z","--",
    "lib",...(cpu ? ["pulmu"] : []),"LICENSE","LICENSES","package.json","pnpm-lock.yaml","pnpm-workspace.yaml");
  for (const file of inputs.split("\0").filter(Boolean).sort()) {
    const path=join(root,file);
    if (!lstatSync(path,{throwIfNoEntry:false})?.isFile()) continue;
    const bytes=readFileSync(path);
    const header=file+"\0"+bytes.length+"\0";
    hash.update(header).update(bytes);
    if (host && !file.startsWith("pulmu/")) host.update(header).update(bytes);
  }
  return {key:hash.digest("hex"),hostKey:host ? host.digest("hex") : ""};
}

function complete(dir,cpu) {
  return ["assets/process.wasm","assets/run.js","licenses/LICENSE",
    ...(cpu ? ["assets/process-worker.js","assets/server-worker.js"] :
      ["assets/pulmu.wasm","assets/pulmu-worker.js","licenses/kwemu"]),
    "tests/windows-apps.html","tests/windows-chrome.html"]
    .every(name=>existsSync(join(dir,name)));
}

export function windowsTestRuntime(options=false,root=resolve(import.meta.dirname,".."),log=process.stdout) {
  if (options.runtime!==undefined) return resolve(options.runtime);
  const rebuild=typeof options==="boolean" ? options : options.rebuild;
  const cpu=!!options["pulmu-cpu"];
  const cache=join(root,"build/windows-dev");
  const current=join(cache,cpu ? "current-pulmu-cpu" : "current");
  const {key,hostKey}=sourceKeys(root,cpu);
  if (!rebuild && existsSync(current)) {
    const [version,name,host]=readFileSync(current,"utf8").split("\n");
    // The live launchers replace the CPU in memory. The Windows side of
    // the runtime must still match, including its lock and frame layout.
    const reusable=version===key || (cpu && options["live-cpu"] && host===hostKey);
    if (reusable && /^runtime-[a-zA-Z0-9]+$/.test(name) && complete(join(cache,name),cpu))
      return join(cache,name);
  }
  // Servers may still be serving an earlier build. Only publish a fresh
  // directory after the compiler and fixtures have both finished.
  log.write("Building the Execute Windows test runtime…\n");
  mkdirSync(cache,{recursive:true});
  const runtime=mkdtempSync(join(cache,"runtime-"));
  execFileSync(process.execPath,[join(root,"lib/build.js"),"--with-tests",...(cpu ? ["--pulmu-cpu"] : []),runtime],
    {stdio:["inherit",log,"inherit"],cwd:root,windowsHide:true});
  if (!complete(runtime,cpu)) throw Error("Incomplete Windows test runtime in "+runtime);
  if (sourceKeys(root,cpu).key===key) {
    const pending=join(runtime,"current");
    writeFileSync(pending,key+"\n"+basename(runtime)+(cpu ? "\n"+hostKey : ""));
    renameSync(pending,current);
  }
  return runtime;
}
