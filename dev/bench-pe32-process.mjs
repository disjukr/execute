// SPDX-License-Identifier: MIT
// Compile one C program twice. Run the i386 PE in process.wasm and
// check its exit code against freestanding Wasm before timing another pair.
import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {mkdtempSync,readFileSync,rmSync,statSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join} from "node:path";
import {parseArgs} from "node:util";
import {runCommand} from "../lib/build-tools.js";
import {summary} from "../pulmu/bench/gap.mjs";
import {readPe32Compiler} from "../pulmu/bench/pe32.mjs";
import {sliceTimings} from "./tier1-runner.mjs";

const cases=["gather","records","stream","branch","sort","points","raster","tokens","callbacks","quantize","links","bins","consume","stereo","blend","extents","layers","scatter","thresholds","palette","repack","lookups","correlation","ratios","smoothing"];
const {values:o,positionals}=parseArgs({allowPositionals:true,options:{
  runtime:{type:"string"},before:{type:"string"},after:{type:"string"},out:{type:"string"},
  rounds:{type:"string",default:"6"},warmup:{type:"string",default:"1"},
  broker:{type:"boolean"},sse2:{type:"boolean"},"merge-rdata":{type:"boolean"},help:{type:"boolean"},
}});
if(o.help) {
  console.log("node dev/bench-pe32-process.mjs [--runtime DIR] --before DIR_OR_WASM --after DIR_OR_WASM"+
    " [--broker] [--sse2] [--merge-rdata] [--rounds N] [--warmup N] [--out FILE] [CASE...]\n"+
    "Supply a Windows runtime built with --with-tests and Zig on PATH. Cases include "+cases.join(", ")+".\n"+
    "Without --runtime each side must be a build directory and uses its own process and libraries.\n"+
    "--merge-rdata links the PE read-only data into its executable section.\n"+
    "--broker compiles worker requests locally and delivers them at the next slice boundary.\n"+
    "--sse2 allows Pentium 4 instructions and vectorization. The default target is Pentium.");
  process.exit(0);
}
if(!o.before || !o.after) throw Error("Expected --before and --after");
if(!o.runtime && ![o.before,o.after].every(path=>statSync(path).isDirectory()))
  throw Error("A standalone compiler needs --runtime DIR");
const names=positionals.length?positionals:cases;
for(const name of names) if(!cases.includes(name)) throw Error("Unknown workload "+name);
const rounds=Number(o.rounds),warmup=Number(o.warmup);
if(!Number.isSafeInteger(rounds)||rounds<1||!Number.isSafeInteger(warmup)||warmup<0)
  throw Error("Expected positive rounds and nonnegative warmup");
const sha=bytes=>createHash("sha256").update(bytes).digest("hex");
const zig=process.env.ZIG??"zig";

function compile(work,name) {
  const file=join(import.meta.dirname,"pe32-process.c");
  const flags=["-O2","-ffreestanding","-fno-builtin","-fno-stack-protector","-DCASE="+name];
  const arch=o.sse2?["-march=pentium4"]:["-march=pentium","-fno-vectorize","-fno-slp-vectorize"];
  runCommand([zig,"cc","-target","x86-windows-gnu",...flags,...arch,"-fno-unroll-loops","-c",file,"-o","guest.obj"],work);
  runCommand([zig,"lld-link","/machine:x86","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    ...(o["merge-rdata"]?["/merge:.rdata=.text"]:[]),"/safeseh:no","/out:guest.exe","guest.obj","exit.lib"],work);
  runCommand([zig,"cc","-target","wasm32-freestanding",...flags,"-nostdlib","-Wl,--no-entry",
    "-Wl,--export=start",file,"-o","reference.wasm"],work);
  const bytes=readFileSync(join(work,"guest.exe"));
  const wasm=new WebAssembly.Module(readFileSync(join(work,"reference.wasm")));
  assert.deepEqual(WebAssembly.Module.imports(wasm),[]);
  const checksum=new WebAssembly.Instance(wasm).exports.start();
  assert.ok(checksum>0);
  return {bytes,checksum};
}

function loadRuntime(dir) {
  const hashes={};
  const read=name=>{
    const data=readFileSync(join(dir,"assets",name));
    hashes[name]=sha(data);
    return data;
  };
  const image=read("process.wasm"),processModule=new WebAssembly.Module(image);
  const source=["process-services.js","pe.js","api-set-schema.js","run.js","threads.js"]
    .map(file=>read(file).toString()).join("\n");
  const [run,Execution]=new Function(source+"\nreturn [runExecutable,ProcessExecution]")();
  const createOptimizer=o.broker && new Function("let onmessage;\n"+read("pulmu-compiler-worker.js")+
    "\nreturn createPulmuOptimizer")();
  const getI386Imports=new Function(read("wow64-imports.js")+"\nreturn wow64Imports");
  const libraries=Object.fromEntries(["kernelbase","ucrtbase","combase","mfplat","mf","shlwapi","ole32","user32",
    "gdi32","shell32","rpcrt4","version","oleaut32"].map(k=>k+".dll").concat([
      "wow64host.exe","i386-kernel32.dll","i386-ntdll.dll","i386-combase.dll","i386-shell32.dll",
      "i386-ole32.dll","i386-rpcrt4.dll","i386-advapi32.dll","i386-shlwapi.dll","i386-msvcrt.dll","i386-gdi32.dll",
    ]).map(name=>[name,read(name)]));
  return {processModule,run,Execution,createOptimizer,getI386Imports,libraries,hashes};
}

const noop=()=>{},now=()=>performance.now();

// Use the real reader, writer and CPU lease protocol, even with one thread.
// The broker option exercises shared Tier 1 without worker scheduling noise.
async function execute({runtime,cpuCompiler},{bytes,checksum}) {
  const {processModule,run,Execution,createOptimizer,getI386Imports,libraries}=runtime;
  const slices=[],jobs=[];
  let core,requests=0,compileMs=0;
  const timing={bindCycles:noop,pause:noop,elapsed:now,resume(){
    while(jobs.length) {
      const [finish,result]=jobs.shift();
      finish(result);
    }
    slices.push({ms:now(),charged:Number(core.threadInstructionCharge())});
  }};
  const execution=new Execution(1,timing);
  execution.attach=function(c) {core=c;Execution.prototype.attach.call(this,c);};
  const jit={hasNotifications:()=>false};
  if(o.broker) {
    const optimize=createOptimizer(cpuCompiler);
    function baseline(message,finish) {
      const t=now();
      jobs.push([finish,optimize(message)]);
      compileMs+=now()-t;
      ++requests;
      return {};
    }
    baseline.depth=()=>jobs.length;
    baseline.offload=true;
    jit.baseline=baseline;
  }
  const begin=now();
  const code=await run(processModule,bytes,noop,
    {cpuCompiler,libraries,getI386Imports,systemDllPaths:true,timing,execution,jit});
  const end=now();
  assert.equal(code,checksum);
  const charged=Number(core.threadInstructionCharge());
  assert.ok(charged>0 && slices.length);
  if(o.broker)assert.ok(requests>0,"No Tier 1 broker request");
  return {...sliceTimings(slices,charged,begin,end),...(o.broker && {requests,compileMs})};
}

const common=o.runtime && loadRuntime(o.runtime);
const report={node:process.version,runtime:common?.hashes["process.wasm"]??null,
  broker:!!o.broker,sse2:!!o.sse2,mergeRdata:!!o["merge-rdata"],rounds,warmup,builds:[],cases:[]};
const builds=["before","after"].map(name=>{
  const runtime=common || loadRuntime(o[name]);
  const bytes=readPe32Compiler(o[name]);
  report.builds.push({name,sha256:sha(bytes),assets:runtime.hashes});
  return {runtime,cpuCompiler:new WebAssembly.Module(bytes)};
});
const work=mkdtempSync(join(tmpdir(),"pulmu-i386-"));
try {
  writeFileSync(join(work,"exit.def"),"LIBRARY kernel32.dll\nEXPORTS\nExitProcess@4\n");
  runCommand([zig,"dlltool","-m","i386","-d","exit.def","-k","-l","exit.lib"],work);
  for(const [index,name] of names.entries()) {
    const input=compile(work,name);
    const samples=[[],[]];
    let charged;
    for(let round=-warmup;round<rounds;round++) {
      for(const i of ((round+index)&1) ? [1,0] : [0,1]) {
        const row=await execute(builds[i],input);
        charged??=row.charged;
        assert.equal(row.charged,charged,name+" changed instruction count");
        if(round>=0)samples[i].push(row);
      }
    }
    const [before,after]=samples;
    const ms=samples.map(rows=>summary(rows.map(row=>row.executionMs)));
    const ratio=summary(after.map((row,i)=>row.executionMs/before[i].executionMs));
    const middleNs=samples.map(rows=>rows.some(row=>row.middleNs===null)?null:summary(rows.map(row=>row.middleNs)));
    report.cases.push({name,sha256:sha(input.bytes),checksum:input.checksum,charged,ms,ratio,middleNs,samples});
    console.log(name,charged,ms.map(x=>x.median.toFixed(2)).join("/")+" ms",
      ratio.median.toFixed(3),"±",ratio.mad.toFixed(3));
  }
} finally {
  rmSync(work,{recursive:true,force:true});
}
// Compare the same numbered rounds across programs. A long-running
// program contributes its full time to the total. Also report one
// vote per program so a single large speedup cannot hide regressions.
const totals=report.builds.map(({name},i)=>{
  const ms=Array.from({length:rounds},(_,round)=>
    report.cases.reduce((time,c)=>time+c.samples[i][round].executionMs,0));
  return {name,ms,...summary(ms)};
});
report.aggregate={programs:report.cases.length,charged:report.cases.reduce((n,c)=>n+c.charged,0),
  totals,ratio:summary(totals[1].ms.map((x,i)=>x/totals[0].ms[i])),
  perProgram:summary(report.cases.map(c=>c.ratio.median))};
console.log(JSON.stringify(report.aggregate,(key,v)=>key==="ms"?undefined:v));
if(o.out)writeFileSync(o.out,JSON.stringify(report)+"\n");
