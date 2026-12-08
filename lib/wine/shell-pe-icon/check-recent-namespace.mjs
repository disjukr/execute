import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { once } from "node:events";
import { mkdtempSync,readFileSync,rmSync,writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join,resolve } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";

const [runtime,optIn,ordinary,authored,...extra]=process.argv.slice(2);
assert.ok(runtime&&optIn&&ordinary&&authored&&!extra.length,
  "Usage: check-recent-namespace.mjs RUNTIME RECENT_SHELL_PE ORDINARY_SHELL_PE AUTHORED_ICON_PE");
const work=mkdtempSync(join(tmpdir(),"execute-recent-visual-"));
const zig=process.env.ZIG??"zig",run=(...args)=>runCommand([zig,...args],work);
const sha=bytes=>createHash("sha256").update(bytes).digest("hex");
const scripts=["process-services.js","pe.js","api-set-schema.js","run.js"];
const read=name=>readFileSync(join(runtime,"assets",name));
const put=(name,data)=>writeFileSync(join(work,name),data);

function verify(launch,core,files) {
  const recent="E:\\Profiles\\테스트\\Recent",foreign="E:\\Other\\Recent",icon="C:\\IconFixtures\\folder-icon.dll";
  const userKey="Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
  const iconKey="Folder\\DefaultIcon";
  const codes=[];
  for(let mode=0;mode<9;mode++) {
    let nextKey=1,nextFile=0x40000001,sourceLookups=0,sourceOpens=0,configChecks=0;
    const registry=new Map(),openFiles=new Map();
    function request(q) {
      if(q.op==="libraryOpen") {
        if(!/^(shell32|kernel32|kernelbase|ntdll)\.dll$/i.test(q.name))
          throw Error("Unexpected guest PE load "+q.name);
        return {status:2};
      }
      if(q.op===7) return {status:0,values:[q.timeout]};
      if(q.op==="registryOpen") {
        if(q.access!==1) throw Error("Registry request must be read-only");
        if(q.path===iconKey && q.handle===0x80000000) {
          ++sourceLookups;
          if(mode===3) return {status:2};
          if(mode===5) return {status:5};
        } else if(q.path!==userKey || q.handle!==0x80000001) {
          throw Error("Unexpected registry authorization "+JSON.stringify(q));
        }
        const handle=nextKey++; registry.set(handle,q.path); return {status:0,values:[handle]};
      }
      if(q.op==="registryClose" && registry.delete(q.handle)) return {status:0};
      if(q.op==="registryQuery" && registry.has(q.handle)) {
        const key=registry.get(q.handle);
        if(key===iconKey ? q.name!=="" : q.name!=="Recent") throw Error("Unexpected registry value "+q.name);
        const text=(key===iconKey?icon+(mode===7?",-not-an-index":",-3"):recent)+"\0";
        const bytes=new Uint8Array(Uint16Array.from(text,c=>c.charCodeAt(0)).buffer);
        if(q.buffer) {
          if(q.capacity!==undefined && q.capacity<bytes.length) throw Error("Short registry destination");
          new Uint8Array(q.buffer).set(bytes);
        }
        return {status:0,values:[1,bytes.length]};
      }
      if(q.op==="guestStat") {
        if(q.path===recent+"\\desktop.ini"){
          ++configChecks;
          return {status:mode===2 ? 1 : mode===4 ? 0x80070005 : mode===8 ? 0x80070003 : 0x80070002};
        }
        if([recent,foreign,"E:\\Profiles\\테스트","E:\\Other"].includes(q.path)) return {status:0};
        throw Error("Unexpected stat outside fixture workspace "+q.path);
      }
      if(q.op==="fileOpen") {
        if(q.path!==icon || q.access!==0x80000000 || q.share!==1 || q.mode!==3 || q.cwd!==undefined)
          throw Error("Unexpected path or write scope "+JSON.stringify(q));
        ++sourceOpens;
        if(mode===6) return {status:2,values:[]};
        const handle=nextFile;nextFile+=4;openFiles.set(handle,0);return {status:0,values:[handle]};
      }
      if(q.op==="fileBeginRead" && openFiles.has(q.handle)) {
        const offset=openFiles.get(q.handle),count=Math.min(q.count,files["icon.bin"].length-offset);
        openFiles.set(q.handle,offset+count); return {status:0,values:[offset,count]};
      }
      if(q.op==="fileRead" && openFiles.has(q.handle)) {
        if(q.offset+q.count>openFiles.get(q.handle)) throw Error("Unreserved read");
        new Uint8Array(q.buffer).set(files["icon.bin"].subarray(q.offset,q.offset+q.count));
        return {status:0,values:[q.count]};
      }
      if(q.op==="fileClose" && openFiles.delete(q.handle)) return {status:0};
      throw Error("Unexpected request "+JSON.stringify(q));
    }
    const result=launch(core,files["probe.exe"],()=>{},{registryProvider:true,request,
      commandLine:"recent-namespace.exe "+mode,
      libraries:{"shell32.dll":files[mode===0?"ordinary.dll":"recent.dll"],"kernelbase.dll":files["kernelbase.dll"]}});
    if(result!==42) throw Error("Guest mode "+mode+" exited "+result);
    if(registry.size||openFiles.size||configChecks!==Number(mode!==0)||
        sourceLookups!==Number([1,3,5,6,7].includes(mode))||
        sourceOpens!==(mode===1?2:mode===6?1:0))
      throw Error("Unexpected accesses "+JSON.stringify({mode,registry:registry.size,openFiles:openFiles.size,
        configChecks,sourceLookups,sourceOpens}));
    codes.push(result);
  }
  return codes;
}

let server,chrome;
try {
  const imports={shell32:["SHGetSpecialFolderLocation","SHGetPathFromIDListW","SHBindToParent",
    "ILFindLastID","ILFree","SHParseDisplayName"],kernel32:["GetModuleHandleW","GetProcAddress","GetCommandLineW"]};
  for(const [name,symbols] of Object.entries(imports)) {
    put(name+".def",["LIBRARY "+name+".dll","EXPORTS",...symbols].join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      "-c",join(import.meta.dirname,"recent-namespace-probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
      "/out:probe.exe","probe.obj","shell32.lib","kernel32.lib");
  const assets={"probe.exe":readFileSync(join(work,"probe.exe")),"recent.dll":readFileSync(resolve(optIn)),
    "ordinary.dll":readFileSync(resolve(ordinary)),"icon.bin":readFileSync(resolve(authored)),
    "kernelbase.dll":read("kernelbase.dll")};
  const wasm=read("process.wasm");
  const launch=runInThisContext(scripts.map(name=>read(name).toString("utf8")).join("\n")+"\nrunExecutable");
  const expected=Array(9).fill(42);
  assert.deepEqual(verify(launch,new WebAssembly.Module(wasm),assets),expected);
  console.log("Node/Wasm: real Recent parent + child + designated guest Folder icon; 9/9 scoped cases");
  if (process.env.CHROME) {
    const html=`<!doctype html><meta charset="utf-8"><output id="result">running</output>
      ${scripts.map(name=>'<script src="/'+name+'"></script>').join("")}
      <script type="module">
      const result=document.querySelector("#result");
      try {
        const load=async path=>new Uint8Array(await (await fetch(path)).arrayBuffer());
        const core=await WebAssembly.compileStreaming(fetch("/process.wasm"));
        const assets=Object.fromEntries(await Promise.all(${JSON.stringify(Object.keys(assets))}.map(async name=>[name,await load("/"+name)])));
        result.textContent="PASS "+JSON.stringify((${verify})(runExecutable,core,assets));
      } catch(error) {result.textContent="FAIL "+String(error);}
      </script>`;
    const content=new Map([["/",[html,"text/html"]],["/process.wasm",[wasm,"application/wasm"]],
      ...scripts.map(name=>["/"+name,[read(name),"text/javascript"]]),
      ...Object.entries(assets).map(([name,bytes])=>["/"+name,[bytes,"application/octet-stream"]])]);
    server=createServer((req,res)=>{
      const resource=content.get(req.url);
      if(!resource) return res.writeHead(404).end();
      res.writeHead(200,{"Content-Type":resource[1],"Cross-Origin-Opener-Policy":"same-origin",
        "Cross-Origin-Embedder-Policy":"require-corp"}).end(resource[0]);
    }).listen(0,"127.0.0.1");
    await once(server,"listening");
    chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage","--disable-gpu","--disable-background-networking",
      "--dump-dom","--virtual-time-budget=30000","--user-data-dir="+join(work,"chrome"),
      "http://127.0.0.1:"+server.address().port+"/"],{stdio:["ignore","pipe","ignore"]});
    let output="";
    for await(const block of chrome.stdout) output+=block;
    assert.match(output,/<output id="result">PASS \[42,42,42,42,42,42,42,42,42\]<\/output>/,output);
    console.log("Chromium: actual AMD64 Recent namespace icon object and scope/ownership checks, 9/9");
  }
  const receipt=Object.fromEntries(Object.entries({...assets,"process.wasm":wasm}).map(([name,bytes])=>[name,sha(bytes)]));
  console.log(JSON.stringify(receipt));
  if(process.env.EXECUTE_RECENT_ICON_ARTIFACT_DIR){
    const to=resolve(process.env.EXECUTE_RECENT_ICON_ARTIFACT_DIR);
    for(const [name,bytes] of Object.entries(assets)) writeFileSync(join(to,name),bytes,{flag:"wx"});
    writeFileSync(join(to,"receipt.json"),JSON.stringify({sha256:receipt,cases:expected,browser:!!process.env.CHROME},null,2)+"\n",{flag:"wx"});
  }
} finally {
  chrome?.kill();
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
