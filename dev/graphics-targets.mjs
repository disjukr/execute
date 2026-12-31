// SPDX-License-Identifier: MIT
// Run unmodified, local Windows graphics targets in the browser guest.
// The Node side only starts Chrome. No input PE runs as a host process.
import {spawn} from "node:child_process";
import {createHash, randomUUID} from "node:crypto";
import {existsSync, lstatSync, mkdtempSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {basename, dirname, extname, join, resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {parseArgs} from "node:util";
import {sampleAio, createAioDriver} from "./aio-gui.mjs";
import {installDriveClock, receiveDriveClock, readRaceHud, scheduleDriveKeys, attachViewRecorder,
  reportLoopInstall, receiveLoopInstalls} from "./trackmania-clock.mjs";
import {sampleSolo, createSoloDriver, SoloDriveError, fixedInputs} from "./trackmania-solo.mjs";
import {targets, apis, compilerFiles, uiFonts} from "../lib/tests/graphics-inputs.js";
import {configureStudy,studyModes} from "./pulmu-reuse.mjs";
import {cpuModes, prepareEngine, promotionPolicy} from "./bench-cpu.mjs";
import {captureBodyTimes,bodyTimes} from "./pulmu-body-times.mjs";
import {installGameAudioMeter} from "./game-audio-meter.mjs";

const {values} = parseArgs({options:{interactive:{type:"boolean"},"tm-solo":{type:"boolean"},
  "tm-fixed-step":{type:"boolean"},"tm-engine":{type:"string"},"reuse-from":{type:"string"},"trace-pulmu":{type:"boolean"},
  "trace-pulmu-execution":{type:"boolean"},
  "tm-views":{type:"boolean"},"tm-reuse-choices":{type:"boolean"},"record-pulmu":{type:"boolean"},"record-page":{type:"string",multiple:true},
  "tm-no-notices":{type:"boolean"},
  "record-image":{type:"string"},"record-stride":{type:"string"},
  "tm-roundtrip":{type:"boolean"},"tm-real-time":{type:"boolean"},"tm-steer":{type:"boolean"},...Object.fromEntries(
  ["runtime","aio","tm","chess","api","timeout","out","compiler-dir","fonts-dir","system-dir","tm-frame-ms","tm-drive-ms","tm-openings","tm-system-config"].map(name=>[name,{type:"string"}]))}});
const interactive=!!values.interactive;
if (interactive && (values.out || values.timeout))
  throw Error("Use --out and --timeout only for automated probes");
const selected = ["aio","tm","chess"].filter(name=>values[name]);
if (selected.length!==1 || (values.api && (selected[0]!=="aio" || !apis.includes(values.api))))
  throw Error("Use --aio FILE [--api "+apis.join("|")+"] or --tm FILE [--tm-solo | --tm-roundtrip] or --chess FILE");
const target=selected[0], exe=resolve(values[target]);
const roundtrip=!!values["tm-roundtrip"];
if (roundtrip && (interactive || target!=="tm")) throw Error("--tm-roundtrip requires automated --tm FILE");
const solo=roundtrip || !!values["tm-solo"] || (interactive && target==="tm");
const api=target==="aio" ? values.api ?? "dx11" : undefined;
const gui=api==="gui";
const label=api ? target+"-"+api : target;
const runtime=resolve(values.runtime ?? "build/windows-tests");
const mode=values["tm-engine"];
if (mode!==undefined && (!solo || interactive || !cpuModes.includes(mode)))
  throw Error("--tm-engine requires automated solo testing with one of "+cpuModes.join(", "));
const choices=!!values["tm-reuse-choices"];
if (choices && mode!=="auto") throw Error("--tm-reuse-choices requires --tm-engine auto");
const repeat=choices || mode==="profile" || mode==="profile-aot";
if (repeat && (!roundtrip || !values["tm-fixed-step"] || !values.out))
  throw Error("Profile comparisons require --tm-fixed-step, --tm-roundtrip and --out");
const engine=mode && prepareEngine("tm="+mode+"="+runtime);
const executionTrace=!!values["trace-pulmu-execution"];
if (executionTrace && values["trace-pulmu"]) throw Error("Select only one Pulmu trace mode");
const detailed=executionTrace || !!values["trace-pulmu"];
if (detailed && (!engine || !values.out))
  throw Error("Pulmu tracing requires --tm-engine and --out");
if (solo && target!=="tm") throw Error("--tm-solo requires --tm FILE");
const realTime=!!values["tm-real-time"];
if (realTime && (!solo || values["tm-frame-ms"]!==undefined))
  throw Error("--tm-real-time requires solo or interactive TrackMania without --tm-frame-ms");
const fixed=!!values["tm-fixed-step"];
const views=!!values["tm-views"];
if (studyModes.includes(mode) && (!fixed || !roundtrip || !values.out || values["record-pulmu"]))
  throw Error("Use a separate startup study with --tm-fixed-step, --tm-roundtrip and --out");
if (values["reuse-from"] && !studyModes.slice(1).includes(mode)) throw Error("--reuse-from requires a reuse engine");
if (views && (!fixed || !values.out || !engine || !roundtrip))
  throw Error("--tm-views requires --tm-fixed-step, --tm-engine, --tm-roundtrip and --out");
let recording;
if (values["record-page"] && !values["record-pulmu"]) throw Error("--record-page requires --record-pulmu");
if (values["record-image"]!==undefined && !values["record-pulmu"]) throw Error("--record-image requires --record-pulmu");
if (values["record-stride"]!==undefined && !values["record-pulmu"]) throw Error("--record-stride requires --record-pulmu");
if (values["record-pulmu"]) {
  if (!fixed || !values.out || !engine || !roundtrip || repeat)
    throw Error("--record-pulmu requires a single --tm-engine, --tm-fixed-step, --tm-roundtrip and --out");
  const {instrumentRecording}=await import("./pulmu-record.mjs");
  recording=instrumentRecording(runtime,engine.override,"tm",{
    entries:values["record-page"],imageName:values["record-image"],
    stride:values["record-stride"]===undefined ? undefined : Number(values["record-stride"]),
  });
}
const frameMs=values["tm-frame-ms"]===undefined ? (fixed ? 40 : undefined) : Number(values["tm-frame-ms"]);
if (frameMs!==undefined && (!solo || !Number.isFinite(frameMs) || frameMs<1 || frameMs>1000))
  throw Error("--tm-frame-ms requires --tm-solo, --tm-roundtrip or interactive --tm, and a frame budget between 1 and 1000 ms");
const limit=solo ? 3600000 : 600000;
const timeout=Number(values.timeout ?? (solo ? 1500000 : gui ? 120000 : target==="chess" ? 150000 : 30000));
if (!Number.isInteger(timeout) || timeout<1000 || timeout>limit) throw Error("Expected timeout in ms between 1000 and "+limit);
const driveMs=Number(values["tm-drive-ms"] ?? (fixed ? Math.min(300000,timeout-1) : 0));
if ((fixed || values["tm-drive-ms"]!==undefined) && (!solo || interactive || !Number.isInteger(driveMs) || driveMs<1000 || driveMs>=timeout))
  throw Error("--tm-drive-ms requires automated solo driving for at least 1000 ms and less than the timeout");
const openings=values["tm-openings"]===undefined ? (fixed ? 1 : undefined) : Number(values["tm-openings"]);
if (openings!==undefined && (!driveMs || !Number.isSafeInteger(openings) || openings<1))
  throw Error("--tm-openings requires a positive start count and --tm-drive-ms as the limit per start");
if (fixed && (frameMs!==40 || realTime || !solo || interactive))
  throw Error("--tm-fixed-step requires an automated solo drive with a 40 ms frame budget");
const quiet=!!values["tm-no-notices"];
if (quiet && (!engine || !fixed || !roundtrip || !values.out))
  throw Error("--tm-no-notices requires --tm-fixed-step, --tm-roundtrip, --tm-engine and --out");
const steer=!!values["tm-steer"] || openings!==undefined;
if (steer && !driveMs) throw Error("--tm-steer requires --tm-drive-ms");
const systemConfig=values["tm-system-config"];
if (systemConfig!==undefined && (!solo || !systemConfig))
  throw Error("--tm-system-config requires a local Default.SystemConfig.Gbx file and a solo or interactive TrackMania session");
const fonts=values["fonts-dir"];
const system=values["system-dir"];
const compiler=values["compiler-dir"];
if (compiler && !api) throw Error("--compiler-dir requires --aio");
const input=readFileSync(exe);
const pe=input.length>=64 ? input.readUInt32LE(60) : 0;
if (!pe || pe>input.length-26 || input.readUInt16LE()!==0x5a4d || input.readUInt32LE(pe)!==0x4550 ||
    input.readUInt16LE(pe+4)!==(target==="tm" ? 0x14c : 0x8664) ||
    input.readUInt16LE(pe+24)!==(target==="tm" ? 0x10b : 0x20b))
  throw Error("Expected "+(target==="tm" ? "i386 PE32" : "AMD64 PE32+")+" executable");
const sha256=createHash("sha256").update(input).digest("hex");

// Serve fixed resources under an unguessable URL on an ephemeral loopback port.
// Snapshot the selected files once. The browser never gets a general file provider.
const files=new Map();
let systemConfigSha256;
if (systemConfig) {
  if (!lstatSync(systemConfig).isFile()) throw Error("Expected a regular TrackMania settings file");
  const snapshot=readFileSync(systemConfig);
  // Tracks and player profiles also start with GBX. Check the SystemConfig
  // class in the Forever header before exposing the file to the guest.
  if (snapshot.length<13 || snapshot.toString("latin1",0,3)!=="GBX" || snapshot.readUInt32LE(9)!==0x0b005000)
    throw Error("Expected a TrackMania Forever SystemConfig.Gbx file");
  systemConfigSha256=createHash("sha256").update(snapshot).digest("hex");
  files.set("tests/content/tm/system-config.gbx",snapshot);
}
const study=configureStudy(engine,"tm",{input:[sha256,systemConfigSha256].join("/"),
  from:values["reuse-from"],detailed});
for (const name of targets[target]) {
  files.set("tests/content/"+target+"/"+name,name===targets[target][0] ? input :
    readFileSync(join(dirname(exe),name)));
}
if (compiler) {
  for (const name of compilerFiles) files.set("tests/content/aio/"+name,readFileSync(join(compiler,name)));
}
if (fonts) {
  for (const name of uiFonts) files.set("tests/content/fonts/"+name,readFileSync(join(fonts,name)));
}
// Mirror an embedding application's DLL search, without accepting any
// path from the browser or including private profiles and host settings.
if (system!==undefined) {
  if (!system || !lstatSync(system).isDirectory()) throw Error("Expected a Windows system directory");
  const entries=[];
  for (const entry of readdirSync(system,{withFileTypes:true})) {
    if (!entry.isFile() || !/^[^\\/:]+\.dll$/i.test(entry.name)) continue;
    const local=join(system,entry.name),stat=lstatSync(local);
    if (!stat.isFile()) continue;
    files.set("tests/content/system/data/"+entries.length,local);
    entries.push({path:entry.name,size:stat.size});
  }
  if (!entries.length) throw Error("No DLLs found in the system directory");
  const schema=entries.find(({path})=>path.toLowerCase()==="apisetschema.dll");
  if (schema) {
    const {extractApiSet}=await import("./windows-host.ts");
    files.set("tests/content/system/apiset",extractApiSet(readFileSync(join(system,schema.path))));
  }
  const directory=input.readUInt16LE(pe+4)===0x14c ? "SysWOW64" : "System32";
  files.set("tests/content/system/index.json",Buffer.from(JSON.stringify({directory,entries,schema:!!schema})));
}
// Solo runs need the installation's own tracks, textures and pack files.
// Serve regular files under numbered URLs. The browser cannot supply paths.
// Profiles, credentials, registry and the host's writable directories stay out.
if (solo) {
  const entries=[];
  function collect(relative) {
    const dir=join(dirname(exe),relative);
    if (!lstatSync(dir).isDirectory()) throw Error("Expected an installation directory "+relative);
    for (const file of readdirSync(dir,{withFileTypes:true})) {
      const path=relative+"/"+file.name;
      if (file.isDirectory()) collect(path);
      else if (file.isFile()) {
        const local=join(dir,file.name);
        const size=lstatSync(local).size;
        files.set("tests/content/tm/data/"+entries.length,local);
        entries.push({path,size});
      }
    }
  }
  for (const dir of ["GameData","Packs"]) collect(dir);
  files.set("tests/content/tm/index.json",Buffer.from(JSON.stringify(entries)));
}
const page="tests/graphics-target.html";
files.set(page,readFileSync(join(runtime,page)));
for (const dir of ["assets","assets/d3d11","assets/directwrite","demo"]) {
  for (const entry of readdirSync(join(runtime,dir),{withFileTypes:true})) {
    if (entry.isFile() && (dir!=="demo" || /\.(css|js|woff2)$/.test(entry.name)))
      files.set(dir+"/"+entry.name,join(runtime,dir,entry.name));
  }
}
if (engine) for (const [name,bytes] of engine.override) {
  if (!files.has("assets/"+name)) throw Error("Missing benchmark asset "+name);
  files.set("assets/"+name,bytes);
}
for (const [name,data] of study?.assets??[]) files.set("assets/"+name,data);
// Only this test server sees the fixed clock and queued key events.
// Keep the two CPU builds and their on-disk assets unmodified.
const clockChannel=fixed && randomUUID();
let loopNotices=false;
if (fixed && !quiet && (["loop","paths","worker"].includes(mode) || promotionPolicy(mode)==="auto")) {
  const path="assets/run.js",source=files.get(path);
  const run=reportLoopInstall((typeof source==="string"?readFileSync(source):source).toString(),clockChannel);
  if (run) {
    files.set(path,Buffer.from(run));
    loopNotices=true;
  } else if (mode!=="worker") throw Error("Missing path installation hook");
}
function fixedWorker(entry) {
  const scheduled=scheduleDriveKeys((typeof entry==="string"?readFileSync(entry):entry).toString(),fixedInputs());
  return Buffer.from(views?attachViewRecorder(scheduled):scheduled);
}
if (fixed) {
  const worker="assets/server-worker.js";
  const keys=fixedInputs();
  files.set(worker,fixedWorker(files.get(worker)));
  const path="assets/process-services.js";
  const source=files.get(path);
  files.set(path,Buffer.concat([typeof source==="string"?readFileSync(source):source,
    Buffer.from("\n;("+installDriveClock.toString()+")("+JSON.stringify(clockChannel)+","+keys.length+","+views+");\n")]));
}
const prefix="/"+randomUUID()+"/";
let packs=0,packBytes=0;
const server=createServer((req,res)=>{
  const path=new URL(req.url,"http://localhost").pathname;
  const file=path.startsWith(prefix) && files.get(path.slice(prefix.length));
  if (!file || req.method!=="GET" || req.headers.host!==server.address().address+":"+server.address().port)
    return res.writeHead(404).end();
  const bytes=typeof file==="string" ? readFileSync(file) : file;
  if (repeat && /^assets\/pulmu-[^/]+\.bin$/.test(path.slice(prefix.length))) {
    ++packs;
    packBytes+=bytes.length;
  }
  const type={".js":"text/javascript",".css":"text/css",".html":"text/html",".wasm":"application/wasm"}[extname(path)];
  res.writeHead(200,{"Content-Type":type ?? "application/octet-stream",
    "Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp",
    "Cross-Origin-Resource-Policy":"same-origin","Referrer-Policy":"no-referrer","Cache-Control":"no-store"});
  res.end(bytes);
});
const root=resolve(tmpdir());
const profile=mkdtempSync(join(root,"execute-graphics-"));
const chromePath=process.env.CHROME || process.env.EXECUTE_TEST_CHROME || (process.platform==="win32" ?
  join(process.env.ProgramFiles ?? "C:/Program Files","Google/Chrome/Application/chrome.exe") : "google-chrome");
let chrome, launchError, socket, driveFrame;
function guestUrl() {
  const params=new URLSearchParams({target,...(system && {system:"local"}),...(solo && {solo:"1"}),...(frameMs && {frameMs}),...(realTime && {realTime:"1"}),
    ...(systemConfig && {systemConfig:"local"}),...(interactive && {interactive:"1"}),...(api && {api}),...(compiler && {compiler:"local"}),...(fonts && {fonts:"local"})});
  if (engine) {
    const policy=promotionPolicy(mode);
    if (policy!==undefined) params.set("promotions",typeof policy==="string" ? policy : policy ? "1" : "0");
  }
  if (executionTrace) params.set("pulmuTrace","execution");
  return "http://127.0.0.1:"+server.address().port+prefix+page+"?"+params+(detailed ? "#trace-pulmu" : "");
}
async function connect() {
  const portFile=join(profile,"DevToolsActivePort");
  const end=Date.now()+15000;
  while (!existsSync(portFile)) {
    if (launchError) throw launchError;
    if (Date.now()>=end || chrome.exitCode!==null) throw Error("Chrome failed to start");
    await sleep(50);
  }
  const port=parseInt(readFileSync(portFile,"utf8"),10);
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(p=>p.type==="page").webSocketDebuggerUrl);
  const calls=new Map();
  let seq=0,jitFailure;
  socket.onmessage=({data})=>{
    const {id,result,error,method,params}=JSON.parse(data);
    if (method==="Runtime.bindingCalled" && params.name==="drivePresented")
      driveFrame?.(Number(params.payload));
    if (method==="Log.entryAdded" && params.entry.text.startsWith("Pulmu worker unavailable"))
      jitFailure ??= params.entry.text;
    calls.get(id)?.(result,error);
  };
  await new Promise((resolve,reject)=>{socket.onopen=resolve; socket.onerror=reject;});
  return (method,params={})=>new Promise((resolve,reject)=>{
    const id=++seq;
    const timer=setTimeout(()=>{calls.delete(id);reject(Error("Timed out waiting for "+method));},15000);
    calls.set(id,(result,error)=>{
      clearTimeout(timer);
      calls.delete(id);
      if (jitFailure) reject(Error(jitFailure));
      else if (error) reject(Error(error.message));
      else resolve(result);
    });
    socket.send(JSON.stringify({id,method,params}));
  });
}

// Runs in the test page. Ignore window chrome, FPS labels and dialog text when
// checking for rotation. A successful Present or a busy title is insufficient.
function sample(chess,solo,aio) {
  const wnd=document.querySelector(".execute-window");
  const canvas=wnd?.querySelector("canvas");
  const dialog=document.querySelector("dialog.execute-message-box[open]");
  const title=wnd?.querySelector(".execute-title")?.textContent;
  const rect=canvas?.getBoundingClientRect();
  const button=(dialog?.querySelector("button[autofocus]") ?? dialog?.querySelector("button"))?.getBoundingClientRect();
  const close=chess && wnd?.querySelector('.execute-caption [data-control="close"]')?.getBoundingClientRect();
  const state={
    status:document.querySelector("#graphics-status")?.textContent,
    title, probe:window.graphicsProbe,
    resumeChoice:chess && !!dialog?.querySelector('input[type="checkbox"]') && dialog.querySelectorAll("button").length===2,
    close:close && [close.x+close.width/2,close.y+close.height/2],
    dialog:dialog?.innerText.slice(0,1400),
    button:button && [button.x+button.width/2,button.y+button.height/2],
    network:canvas?.dataset.dialog && title==="Network check" &&
      [rect.x+rect.width*(solo?0.4:0.564),rect.y+rect.height*0.754],
    ms:Math.round(performance.now()),
  };
  if (!canvas || dialog || rect.width<64 || rect.height<64 || canvas.dataset.dialog) return state;
  const scratch=document.createElement("canvas");
  scratch.width=64;
  scratch.height=48;
  const ctx=scratch.getContext("2d");
  ctx.drawImage(canvas,canvas.width*0.1,canvas.height*0.1,canvas.width*0.8,canvas.height*0.8,0,0,64,48);
  const pixels=ctx.getImageData(0,0,64,48).data;
  let colored=0, changed=0;
  const prev=window.previousPixels;
  for (let i=0;i<pixels.length;i+=4) {
    const r=pixels[i],g=pixels[i+1],b=pixels[i+2];
    if (pixels[i+3]>200 && Math.max(r,g,b)-Math.min(r,g,b)>48) colored++;
    if (prev && Math.abs(r-prev[i])+Math.abs(g-prev[i+1])+Math.abs(b-prev[i+2])>100) changed++;
  }
  if (colored>=125) {
    state.colored=colored;
    state.changed=changed;
    window.previousPixels=pixels;
  }
  if (solo) state.solo=solo(canvas,rect);
  if (aio) state.gui=aio(wnd,canvas,rect,scratch);
  if (chess && colored>=125) {
    // Check the default Windows 7 camera and piece set in client units. A
    // 13x13 patch tolerates different antialiasing and fractional desktop DPI.
    scratch.width=800;
    scratch.height=497;
    ctx.drawImage(canvas,0,0,800,497);
    const data=ctx.getImageData(0,0,800,497).data;
    function patch(x,y) {
      let dark=0,light=0,selected=0;
      for (let j=y-6;j<=y+6;j++) for (let i=x-6;i<=x+6;i++) {
        const off=(j*800+i)*4,r=data[off],g=data[off+1],b=data[off+2];
        if (r<67 && g<70 && b<85) dark++;
        if (b-r>7 && b>90) light++;
        if (b-r>24 && b>215) selected++;
      }
      return {dark,light,selected};
    }
    function rank(y,step,side) {
      let pieces=0;
      for (let i=0;i<8;i++) if (patch(Math.round(400+(i-3.5)*step),y)[side]>85) pieces++;
      return pieces;
    }
    const whites=rank(334,54.5,"light"),blacks=rank(146,45.5,"dark");
    const advanced=rank(181,47,"dark")+rank(217,48.5,"dark");
    const e2=patch(425,334),e4=patch(425,242);
    state.board={
      rect:[rect.x,rect.y,rect.width,rect.height],
      ready:whites===8 && blacks===8 && !advanced,
      selected:patch(425,309).selected>70 && patch(425,269).selected>70,
      moved:e2.light<50 && e4.light>80,
      advanced,whites,blacks,
    };
  }
  return state;
}

// Inspect the benchmark origin only after a successful exit. A cold
// launch or an IndexedDB module hit cannot stand in for a profile replay.
async function historySize(choices) {
  const db=await new Promise((accept,reject)=>{
    const open=indexedDB.open("execute-pulmu-pages");
    open.onupgradeneeded=()=>open.transaction.abort();
    open.onerror=()=>reject(open.error);
    open.onsuccess=()=>accept(open.result);
  });
  try {
    const stores=["profiles","modules"];
    const tx=db.transaction(stores,"readonly");
    const queries=stores.map(name=>tx.objectStore(name).count());
    if (choices) queries.push(tx.objectStore("profiles").count(
      IDBKeyRange.bound(["passes/1/"],["passes/1/\uffff"])));
    const [profiles,modules,choicePages]=await Promise.all(queries.map(count=>new Promise((accept,reject)=>{
      count.onsuccess=()=>accept(count.result);
      count.onerror=()=>reject(count.error);
    })));
    return {profiles,modules,choicePages};
  } finally { db.close(); }
}

async function run(call,training) {
  const first=repeat && !training;
  const out=values.out && resolve(values.out,first?"training":".");
  if (out) mkdirSync(out,{recursive:true});
  let driveSamples;
  async function capture(suffix) {
    if (!out) return;
    await study?.stage(call,suffix);
    if (recording) await recording.stage(call,suffix);
    const {data}=await call("Page.captureScreenshot",{format:"png"});
    writeFileSync(join(out,label+"-"+suffix+".png"),Buffer.from(data,"base64"));
    if (detailed && ["menu","white","ready","start","drive","driven"].includes(suffix)) {
      // Detailed runs are separate from timing. Keep the smaller
      // cumulative counters at stage boundaries for interval deltas.
      const costs=suffix==="drive" || suffix==="driven";
      const sample=costs ? ", samples:("+captureBodyTimes+")(pulmuSnapshot())" : "";
      const expression = "({capturedMs:performance.now(), audio:gameAudio(), stats:pulmuStats(), threads:pulmuThreads()"+sample+"})";
      const snapshot = await call("Runtime.evaluate", {expression, returnByValue:true});
      if (!snapshot.result?.value) throw Error("No CPU trace at " + suffix);
      const {samples,...summary}=snapshot.result.value;
      writeFileSync(join(out,"pulmu-"+suffix+".json"),JSON.stringify(summary)+"\n");
      if (suffix==="drive") driveSamples=samples;
      if (suffix==="driven" && driveSamples) {
        const times=bodyTimes(samples,driveSamples);
        // Reuse the same boundary and defer the extra report until
        // after the measured drive. No additional sampling in the game.
        writeFileSync(join(out,"pulmu-start-costs.json"),JSON.stringify(bodyTimes(driveSamples))+"\n");
        writeFileSync(join(out,"pulmu-drive-costs.json"),JSON.stringify(times)+"\n");
        if (samples.promotions) {
          const stage=({session,capturedMs,promotions})=>({session,capturedMs,promotions});
          writeFileSync(join(out,"pulmu-drive-promotions.json"),
            JSON.stringify({start:stage(driveSamples),end:stage(samples)})+"\n");
        }
      }
    }
  }
  async function click([x,y]) {
    for (const type of ["mouseMoved","mousePressed","mouseReleased"]) {
      await call("Input.dispatchMouseEvent",{type,x,y,button:"left",buttons:type==="mousePressed"?1:0,clickCount:1});
      if ((solo || gui) && type!=="mouseReleased") await sleep(180);
    }
  }
  const url=guestUrl();
  const report={target,api,sha256,systemConfigSha256,d3d9FrameBudgetMs:realTime ? false : frameMs ?? (solo ? "auto" : undefined),localCompiler:!!compiler,localFonts:!!fonts,changedSamples:0,longestAnimationMs:0};
  if (engine || fixed) {
    report.engine=first && !choices ? {...engine.config,mode:"profile",sha256:engine.trainingSha256} : engine?.config;
    report.detailed=detailed || !!recording;
    if (executionTrace) report.traceMode="execution";
    if (views) report.views=true;
    report.inputs={driveMs,steer,openings,roundtrip,fixed,presentKeys:fixed||undefined};
    if (quiet) report.inputs.notices=false;
  }
  if (fixed && !training) await call("Page.enable");
  await study?.install(call);
  if (recording) await recording.install(call);
  if (detailed && !training) await call("Page.addScriptToEvaluateOnNewDocument",{
    source:"("+installGameAudioMeter+")()",
  });
  if (loopNotices && !training) await call("Page.addScriptToEvaluateOnNewDocument",{
    source:"("+receiveLoopInstalls.toString()+")("+JSON.stringify(clockChannel)+")",
  });
  if (fixed && !training) await call("Page.addScriptToEvaluateOnNewDocument",{
    source:"("+receiveDriveClock.toString()+")("+JSON.stringify(clockChannel)+","+readRaceHud.toString()+")",
  });
  const driver=solo && createSoloDriver(call,capture,report,sleep,driveMs,steer,openings,fixed);
  if (steer) {
    driveFrame=driver.frame;
    if (!training) {
      await call("Runtime.enable");
      await call("Runtime.addBinding",{name:"drivePresented"});
    }
  }
  const shell=gui && createAioDriver(click,capture,report);
  if (solo) await call("Emulation.setFocusEmulationEnabled",{enabled:true});
  const expression="("+sample.toString()+")("+(target==="chess")+","+(solo ? sampleSolo.toString() : "false")+","+
    (gui ? sampleAio.toString() : "false")+")";
  const end=Date.now()+timeout;
  await call("Log.enable");
  await call("Page.navigate",{url});
  let state, captured=false, clicked=false, networkStart,networkAttempt,boardStart, replyStart, resumeStart, animationStart, animationChanges=0;
  while (Date.now()<end) {
    await sleep(100);
    const value=await call("Runtime.evaluate",{expression,returnByValue:true});
    if (value.exceptionDetails) throw Error(value.exceptionDetails.exception?.description);
    state=value.result.value;
    if (!state) continue;
    if (target==="chess" && state.title && !report.title) await capture("window");
    if (state.title) report.title=state.title;
    if (state.colored) report.firstColorMs ??= state.ms;
    if (state.changed>=32) report.changedSamples++;
    // An empty GDI paint after a present can hide almost every frame. Require
    // motion through consecutive colored samples before accepting a benchmark.
    if (!state.colored) {
      animationStart=undefined;
      animationChanges=0;
    } else {
      if (animationStart!==undefined && state.changed>=32) animationChanges++;
      animationStart??=state.ms;
      if (animationChanges>=3) report.longestAnimationMs=Math.max(report.longestAnimationMs,state.ms-animationStart);
    }
    if (!captured && report.longestAnimationMs>=500 && state.colored && !state.dialog) {
      await capture("frame");
      captured=true;
    }
    if (state.board && !state.status && !report.replyMs && state.title==="Chess Titans") {
      const {ready,selected,moved,advanced,rect}=state.board;
      const point=(x,y)=>[rect[0]+x*rect[2]/800,rect[1]+y*rect[3]/497];
      if (!ready) boardStart=undefined;
      else boardStart ??= state.ms;
      if (!report.boardMs && ready && state.ms-boardStart>=400) {
        report.boardMs=state.ms;
        await capture("board");
        // Close the bottom-left introductory tip in the fresh guest profile.
        await click(point(264,414));
      } else if (report.boardMs && ready && !report.pickMs && state.ms-report.boardMs>750) {
        await click(point(426,343));
        report.pickMs=state.ms;
      } else if (report.pickMs && !report.selectedMs && selected) {
        report.selectedMs=state.ms;
        await capture("selected");
        await click(point(424,265));
      } else if (report.selectedMs && moved) {
        report.moveMs ??= state.ms;
        if (advanced) {
          replyStart ??= state.ms;
          if (state.ms-replyStart>=750) {
            await capture("reply");
            report.replyMs=state.ms;
            if (!state.close) throw Error("No Chess Titans caption close button");
            await click(state.close);
          }
        } else replyStart=undefined;
      }
    }
    if (target==="chess" && report.replyMs && state.probe?.firstExitMs) {
      report.firstExitMs=state.probe.firstExitMs;
      if (state.dialog && state.resumeChoice && state.button && !report.promptMs) {
        await capture("resume");
        report.promptMs=state.ms;
        await click(state.button);
        clicked=true;
      }
      if (report.promptMs && !report.resumedMs) {
        if (state.board?.moved && state.board.whites===7 && state.board.advanced) {
          resumeStart??=state.ms;
          if (state.ms-resumeStart>750) {
            await capture("resumed");
            report.resumedMs=state.ms;
            if (!state.close) throw Error("No close button after resuming the saved game");
            await click(state.close);
          }
        } else resumeStart=undefined;
      }
    }
    if (state.status) break;
    if (shell) await shell.step(state);
    // Saved settings can skip the native network question and go
    // directly to the in-game offline prompt.
    if (driver && !state.network) {
      try { await driver.step(state); }
      catch (error) {
        if (!(error instanceof SoloDriveError)) throw error;
        report.driveError=error.message;
        delete report.medianOpeningFps;
        break;
      }
      if (!roundtrip && driver.complete) break;
    }
    if (target==="tm" && state.network) {
      networkStart??=state.ms;
      // Let the modal surface finish showing before dispatching a click.
      if (state.ms-networkStart>=500 && (!clicked || state.ms-networkAttempt>=2500)) {
        if (!clicked) await capture("network");
        await click(state.network);
        networkAttempt=state.ms;
        clicked=true;
      }
    }
    if (state.dialog && (!clicked || solo)) {
      report.dialog=state.dialog;
      await capture("dialog");
      if (api && /benchmark/i.test(state.dialog) && /\bFrames\s*:\s*[1-9]/.test(state.dialog) && state.button) {
        await click(state.button);
        clicked=true;
      } else break;
    }
  }
  if (driver) await driver.release();
  const driven=!!driver?.complete && !roundtrip && !report.driveError;
  if (!state?.status && !report.dialog && !driven && !report.driveError) await capture("timeout");
  if (target==="chess" && state?.status && report.title) {
    await capture("end");
    if (report.resumedMs && state.status==="Exit code 0") report.closedMs=state.ms;
  }
  report.status=report.driveError || state?.status || (driven ? "A01 solo acceleration and road motion verified" :
    report.dialog ? "blocked by dialog" : "timed out");
  report.probe=state?.probe;
  if (loopNotices) {
    const receipt=await call("Runtime.evaluate",{expression:"window.installedLoops",returnByValue:true});
    report.installedLoops=receipt.result.value;
  }
  report.ok=roundtrip ? !!report.stages?.quit && report.status==="Exit code 0" :
    gui ? !!report.restoredMs && report.status==="Exit code 0" :
    solo ? driven : target==="chess" ? !!report.closedMs :
    report.status==="Exit code 0" && clicked && (target==="tm" || (!!api && report.longestAnimationMs>=500));
  if (driveMs && !(report.drive?.frames>=2)) report.ok=false;
  if (steer && !report.drive?.opening) report.ok=false;
  if (openings && report.openings.length!==openings) report.ok=false;
  if (engine && report.probe?.promotions!==promotionPolicy(mode)) {
    report.ok=false;
    report.engineError="The test page did not apply the requested CPU policy. Rebuild with tests.";
  }
  if (report.ok) await study?.save(call,out);
  if (recording) await recording.save(call,out);
  if (detailed) {
    const snapshot=await call("Runtime.evaluate",{expression:"({...pulmuSnapshot(),audio:gameAudio()})",returnByValue:true});
    if (!snapshot.result?.value?.threads?.length) {
      report.ok=false;
      report.traceError="Missing Pulmu samples";
    } else if (executionTrace && snapshot.result.value.threads.some(t=>t.traceMode!=="execution")) {
      report.ok=false;
      report.traceError="The runtime did not provide execution-only Pulmu samples";
    } else {
      writeFileSync(join(out,"pulmu.json"),JSON.stringify(snapshot.result.value)+"\n");
    }
  }
  if (system && !report.probe?.systemFiles) {
    report.ok=false;
    report.systemError="The guest did not load the system DLL index. Rebuild the test pages.";
  }
  if (systemConfig && !report.probe?.systemConfigRead) {
    report.ok=false;
    report.systemConfigError="The guest did not read the selected settings snapshot";
  }
  if (repeat && report.ok) {
    const size=await call("Runtime.evaluate",{expression:"("+historySize.toString()+")("+choices+")",awaitPromise:true,returnByValue:true});
    const {profiles,modules,choicePages}=size.result?.value ?? {};
    report.history={profiles,modules,choicePages,packs,packBytes,training};
    if (!profiles || (choices && choicePages!==profiles) || modules!==0 || !!packs!==!!(training && engine.replay)) {
      report.ok=false;
      report.engineError="Incomplete profile, unexpected compiled page cache or wrong AOT pack policy";
    }
  }
  const json=JSON.stringify(report,null,2);
  if (out) writeFileSync(join(out,label+".json"),json+"\n");
  console.log(json);
  if (!report.ok) process.exitCode=1;
  return report;
}
try {
  await new Promise((done,fail)=>server.once("error",fail).listen(0,"127.0.0.1",done));
  const args=["--user-data-dir="+profile,"--window-size=1280,900","--no-first-run","--no-default-browser-check"];
  const mode=interactive ? ["--app="+guestUrl()] : ["--headless=new","--remote-debugging-port=0","about:blank"];
  chrome=spawn(chromePath,[...args,...mode],{stdio:"ignore",windowsHide:!interactive});
  if (interactive) {
    // No debug port, screen capture, synthetic input or measurement deadline.
    let stopped=false;
    const closed=new Promise((done,fail)=>{
      chrome.once("error",fail);
      chrome.once("close",code=>code && !stopped ? fail(Error("Chrome exited with "+code)) : done());
    });
    const stop=()=>{ stopped=true; chrome.kill(); };
    process.once("SIGINT",stop);
    console.log("Interactive guest. Close the Chrome window to stop. Guest writes are temporary.");
    try { await closed; }
    finally { process.off("SIGINT",stop); }
  } else {
    chrome.on("error",err=>launchError=err);
    const call=await connect();
    const first=await run(call);
    if (repeat && first.ok) {
      // Reuse only origin history. A fresh document creates a fresh
      // guest and a fresh simulation clock on the same CDP session.
      driveFrame=undefined;
      await call("Page.navigate",{url:"about:blank"});
      if (engine.replay) files.set("assets/server-worker.js",fixedWorker(engine.replay));
      await run(call,first);
    }
  }
} finally {
  socket?.close();
  if (chrome?.pid && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=new Promise(done=>chrome.once("close",done));
    chrome.kill();
    await closed;
  }
  server.closeAllConnections();
  server.close();
  if (dirname(profile)===root && basename(profile).startsWith("execute-graphics-"))
    rmSync(profile,{recursive:true,force:true,maxRetries:5,retryDelay:100});
}
