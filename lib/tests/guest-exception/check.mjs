// Isolated future acceptance: no runtime build options, browser patching,
// companion DLLs, real host Windows process, or synthetic exception delivery.
import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { runInThisContext } from "node:vm";

assert.ok(process.argv[2],"Pass an Execute --with-tests build directory");
const out=resolve(process.argv[2]);
const expectMissing=process.argv.includes("--expect-missing");
const zig=process.env.ZIG ?? "zig";
const work=mkdtempSync(join(tmpdir(),"execute-guest-exception-"));
const types={
  control:["EXECUTE_SEH_CONTROL"],
  "delay-observe":["EXECUTE_DELAY_OBSERVE"],
  unhandled:["EXECUTE_SEH_UNHANDLED"],
  nested:["EXECUTE_SEH_NESTED"],
  "delay-raise":["EXECUTE_SEH_NESTED","EXECUTE_DELAY_RAISE"],
};

async function check(run,expectMissing) {
  const outcomes=[];
  const branches=["name","ordinal-o"];
  for (const [test,modes,expected] of [
    ["control",["name"],42],
    ["delay-observe",branches,42],
    ["unhandled",branches,0x80000100],
    ["nested",branches,42],
    ["delay-raise",branches,42],
  ]) {
    for (const mode of modes) {
      const blocked=expectMissing && !["control","delay-observe"].includes(test);
      let code,error;
      try { code=await run(test,mode); } catch (issue) { error=String(issue); }
      if (!blocked) {
        if (error || code!==expected) throw Error(test+"/"+mode+": "+(error ?? code)+", expected "+expected);
        outcomes.push(test+"/"+mode+"="+code);
        continue;
      }
      const missingPatterns={
        unhandled:/Missing export RaiseException in kernel32[.]dll\b/i,
        nested:/Missing export (?:RaiseException in kernel32|__C_specific_handler in ntdll)[.]dll\b/i,
        "delay-raise":/Missing export (?:DelayLoadFailureHook in kernel32|__C_specific_handler in ntdll)[.]dll\b/i,
      };
      if (!error || !missingPatterns[test].test(error))
        throw Error(test+"/"+mode+": expected exact missing guest exception dependency, got "+(error ?? code));
      outcomes.push(test+"/"+mode+"="+error);
    }
  }
  return outcomes;
}

let server,chrome,socket;
try {
  const runZig=(...args)=>execFileSync(zig,args,{cwd:work});
  for (const [dll,lines] of Object.entries({
    kernel32:["RaiseException","DelayLoadFailureHook","ResolveDelayLoadedAPI","GetModuleHandleW",
      "GetCommandLineW","GetCurrentProcessId","GetCurrentThreadId"],
    ntdll:["RtlPcToFileHeader","__C_specific_handler"],
    "delay-exception-target":["FixtureNamedEntry @1","FixtureOrdinalEntry @73 NONAME"],
  })) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+lines.join("\n")+"\n");
    runZig("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  const cases={};
  for (const [name,defines] of Object.entries(types)) {
    runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fms-extensions","-fno-stack-protector",
      ...defines.map(define=>"-D"+define),"-c",join(import.meta.dirname,"guest.c"),"-o",name+".obj");
    const delay=name.startsWith("delay-") ? ["/delayload:delay-exception-target.dll","delay-exception-target.lib"] : [];
    runZig("lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib","/timestamp:0",
      "/fixed","/base:0x140000000","/out:"+name+".exe",name+".obj","kernel32.lib","ntdll.lib",...delay);
    cases[name]=readFileSync(join(work,name+".exe"));
  }

  // Require the actual compiler/linker-generated guest exception directory,
  // not a hand-built record with a JS stub pretending to be a C handler.
  for (const name of ["nested","delay-raise"]) {
    const pe=cases[name], opt=pe.readUInt32LE(60)+24;
    const start=pe.readUInt32LE(opt+112+3*8), size=pe.readUInt32LE(opt+116+3*8);
    assert.ok(start && size>=24 && !(size%12),"Missing AMD64 exception directory: "+name);
    const fileOffset=rva=>{
      for (let i=0;i<pe.readUInt16LE(opt-18);++i) {
        const section=opt+pe.readUInt16LE(opt-4)+40*i;
        const base=pe.readUInt32LE(section+12),length=pe.readUInt32LE(section+16);
        if(rva>=base && rva-base<length)return pe.readUInt32LE(section+20)+rva-base;
      }
      throw Error("Unmapped generated fixture RVA: "+rva);
    };
    const flags=[];
    for(let i=0;i<size;i+=12)
      flags.push(pe[fileOffset(pe.readUInt32LE(fileOffset(start+i)+8))]>>3);
    assert.ok(flags.filter(flag=>flag&1).length>=1 && flags.filter(flag=>flag&2).length>=1,
      "Missing compiler-generated filter/cleanup metadata: "+flags);
    assert.ok(pe.includes(Buffer.from("__C_specific_handler\0")),"Missing AMD64 C language handler: "+name);
  }
  for (const name of ["delay-observe","delay-raise"]) {
    const pe=cases[name],opt=pe.readUInt32LE(60)+24;
    assert.ok(pe.readUInt32LE(opt+112+13*8),"Missing authentic linker's delay import directory");
    assert.ok(!existsSync(join(work,"delay-exception-target.dll")));
  }

  const read=p=>readFileSync(join(out,p));
  const assets=["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"];
  const run=runInThisContext(assets.map(name=>read("assets/"+name)).concat("runExecutable").join("\n"));
  const wasm=read("assets/process.wasm"),module=new WebAssembly.Module(wasm);
  const node=await check((type,commandLine)=>run(module,cases[type],()=>{},{commandLine}),expectMissing);
  console.log("Node/Wasm\n"+node.join("\n"));

  if (process.env.CHROME) {
    const html=`<!doctype html><output id="result"></output><script type="module">
      import { runProcessGroup } from "/process-group.js";
      const result=document.querySelector("#result");
      try {
        const module=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
        const outcomes=await (${check})(async(type,commandLine)=>{
          const file=new Uint8Array(await(await fetch("/"+type+".exe")).arrayBuffer());
          const app="C:"+String.fromCharCode(92)+type+".exe";
          return runProcessGroup(module,{[app]:file},app,()=>{},{
            commandLine,baseURL:new URL("/assets/",location.href),display:document.body,
          });
        },${expectMissing});
        result.textContent=JSON.stringify({outcomes});
      }catch(error){result.textContent=JSON.stringify({error:String(error)});}
    </script>`;
    const routes=new Map([["/",[html,"text/html"]],["/process-group.js",[read("process-group.js"),"text/javascript"]]]);
    for (const name of [...assets,"server-worker.js","process-worker.js","process.wasm","process-server.wasm"]) {
      const path="/assets/"+name;
      routes.set(path,[read(path.slice(1)),name.endsWith(".wasm") ? "application/wasm" : "text/javascript"]);
    }
    for (const [name,bytes] of Object.entries(cases)) routes.set("/"+name+".exe",[bytes,"application/octet-stream"]);
    server=createServer((req,res)=>{
      const value=routes.get(req.url);
      if(!value){res.writeHead(404).end();return;}
      res.writeHead(200,{"Content-Type":value[1],"Cross-Origin-Opener-Policy":"same-origin",
        "Cross-Origin-Embedder-Policy":"require-corp"}).end(value[0]);
    });
    await new Promise((done,reject)=>{server.once("error",reject);server.listen(0,"127.0.0.1",done);});
    chrome=spawn(process.env.CHROME,["--headless=new","--no-first-run","--remote-debugging-port=0",
      "--user-data-dir="+work,"about:blank"],{stdio:"ignore"});
    async function wait(fn) {
      for(let i=0;i<350;++i){const value=await fn();if(value)return value;await sleep(100);}
      throw Error("Timed out waiting for the AMD64 exception Chromium fixture");
    }
    const active=join(work,"DevToolsActivePort");
    await wait(()=>existsSync(active));
    const port=readFileSync(active,"utf8").split("\n")[0];
    const [page]=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
    socket=new WebSocket(page.webSocketDebuggerUrl);
    await new Promise((done,reject)=>{socket.onopen=done;socket.onerror=reject;});
    let next=0;
    const pending=new Map();
    socket.onmessage=({data})=>{const reply=JSON.parse(data);pending.get(reply.id)?.(reply.result);pending.delete(reply.id);};
    function call(method,params) {
      const id=++next;
      return new Promise(done=>{pending.set(id,done);socket.send(JSON.stringify({id,method,params}));});
    }
    await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port});
    const pageResult=await wait(async()=>{
      const reply=await call("Runtime.evaluate",{expression:"document.querySelector('#result')?.textContent",returnByValue:true});
      return reply?.result?.value;
    });
    const browser=JSON.parse(pageResult);
    assert.ok(!browser.error,browser.error);
    assert.equal(browser.outcomes.length,node.length);
    console.log("Chromium initial Worker\n"+browser.outcomes.join("\n"));
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close");
    chrome.kill();
    await closed;
  }
  if (server) await new Promise(done=>server.close(done));
  rmSync(work,{recursive:true,force:true});
}
