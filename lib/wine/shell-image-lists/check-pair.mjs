import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { once } from "node:events";
import { mkdtempSync,readFileSync,rmSync,writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";

const [runtime,capsule,peDir]=process.argv.slice(2);
assert.ok(runtime && capsule,"usage: check-pair.mjs RUNTIME CAPSULE [VERIFIED_COMCTL_PE_BUNDLE]");
const work=mkdtempSync(join(tmpdir(),"execute-shell-list-pair-"));
const zig=process.env.ZIG??"zig", src=import.meta.dirname;
const run=(...args)=>runCommand([zig,...args],work);
const scripts=["process-services.js","pe.js","api-set-schema.js","run.js"];
const read=name=>readFileSync(join(runtime,"assets",name));
const sha=bytes=>createHash("sha256").update(bytes).digest("hex");

function importLib(dll,symbols) {
  writeFileSync(join(work,dll+".def"),`LIBRARY ${dll}.dll\nEXPORTS\n${symbols.join("\n")}\n`);
  run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}

function verify(run,wasm,files,libs) {
  const compat={"kernelbase.dll":files["kernelbase.dll"],"shell32.dll":libs["shell32.dll"]};
  const absent=run(wasm,files["absent.exe"],()=>{},{libraries:compat});
  if (absent!==42) throw Error("Absent provider failed at guest code "+absent);
  try {
    run(wasm,files["ordinal.exe"],()=>{},{libraries:{...compat,"shell32.dll":files["default-shell.dll"]}});
    throw Error("Default Shell32 unexpectedly exports ordinal 71");
  } catch (err) {
    if (!/Missing export #71 .*shell32\.dll/i.test(String(err))) throw err;
  }
  if (!files["pair.exe"]) return "missing provider and default ordinal rejection";
  let next=1;
  const handles=new Map(),opens=new Map();
  function request(q) {
    if (q.op==="libraryOpen") {
      const name=q.name.toLowerCase();
      if (!Object.hasOwn(libs,name)) return {status:2};
      const handle=next++,data=libs[name],path="C:\\ShellPairFixture\\"+name;
      new Uint16Array(q.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
      handles.set(handle,data);
      opens.set(name,(opens.get(name)??0)+1);
      return {status:0,values:[handle,data.length,path.length]};
    }
    if (q.op==="libraryRead") {
      const data=handles.get(q.handle);
      if (!data || q.offset+q.count>data.length) throw Error("Bad harness library read");
      new Uint8Array(q.buffer).set(data.subarray(q.offset,q.offset+q.count));
      return {status:0,values:[q.count]};
    }
    if (q.op==="libraryClose" && handles.delete(q.handle)) return {status:0,values:[]};
    if (q.op===7) return {status:0,values:[q.timeout]};
    throw Error("Unexpected test harness operation "+q.op);
  }
  const result=run(wasm,files["pair.exe"],()=>{},{request,wineGdiMemoryNamespace:1});
  if (result!==42) throw Error("Same COMCTL Shell #71 fixture failed at guest code "+result+" (pair-probe.c)");
  if (opens.get("comctl32.dll")!==1 || handles.size) throw Error("Expected one COMCTL32 PE mapping and closed read handles");
  return "same-module ordinal #71 drew full 16/32 real BGRA via ordinary ImageList_Draw; paired lifetime passed";
}

let server,chrome;
try {
  importLib("shell32",["Shell_GetImageLists @71 NONAME","ExecuteTestRetireShellImageLists"]);
  importLib("kernel32",["GetModuleHandleW","GetProcAddress"]);
  importLib("comctl32",["ImageList_GetIconSize","ImageList_GetImageCount","ImageList_Destroy",
    "ImageList_Draw","HIMAGELIST_QueryInterface"]);
  importLib("gdi32",["CreateCompatibleDC","CreateDIBSection","SelectObject","DeleteDC","DeleteObject"]);
  function compile(name,absent,ordinal=false) {
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      ...(absent?["-DABSENT_PROVIDER"]:[]),...(ordinal?["-DORDINAL_ONLY"]:[]),
      "-c",join(src,"pair-probe.c"),"-o",name+".obj");
    run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+name+".exe",name+".obj","shell32.lib","kernel32.lib",...(absent?[]:["comctl32.lib","gdi32.lib"]));
    return readFileSync(join(work,name+".exe"));
  }
  const wasm=read("process.wasm");
  const files={"absent.exe":compile("absent",true),"ordinal.exe":compile("ordinal",true,true),
    "kernelbase.dll":read("kernelbase.dll"),"default-shell.dll":read("shell32.dll")};
  const libs={"shell32.dll":readFileSync(join(capsule,"shell32.dll"))};
  if(peDir) {
    files["pair.exe"]=compile("pair",false);
    const manifest=JSON.parse(readFileSync(join(peDir,"manifest.json"),"utf8"));
    assert.equal(sha(wasm),manifest.wasm,"Fixture is for a different guest runtime");
    for (const [name,digest] of Object.entries(manifest.libraries)) {
      assert.match(name,/^(?:gdi32|ntdll|win32u|advapi32|kernel32|ucrtbase|user32|comctl32)\.dll$/);
      const bytes=readFileSync(join(peDir,name));
      assert.equal(sha(bytes),digest,name);
      libs[name]=bytes;
    }
  }
  const execute=runInThisContext(scripts.map(name=>read(name).toString("utf8")).join("\n")+"\nrunExecutable");
  console.log("Node/Wasm:",verify(execute,new WebAssembly.Module(wasm),files,libs));

  if (process.env.CHROME) {
    const html=`<!DOCTYPE html><output id="result">running</output>
      ${scripts.map(name=>'<script src="/'+name+'"></script>').join("")}
      <script type="module">
      const out=document.getElementById("result");
      const get=async(path,keys)=>Object.fromEntries(await Promise.all(keys.map(async key=>
        [key,new Uint8Array(await (await fetch(path+key)).arrayBuffer())])));
      try {
        const core=await WebAssembly.compileStreaming(fetch("/process.wasm"));
        out.textContent="PASS "+(${verify})(runExecutable,core,
          await get("/probe/",${JSON.stringify(Object.keys(files))}),
          await get("/lib/",${JSON.stringify(Object.keys(libs))}));
      } catch (error) { out.textContent="FAIL "+String(error); }
      </script>`;
    const content=new Map([["/",[html,"text/html"]],["/process.wasm",[wasm,"application/wasm"]],
      ...scripts.map(name=>["/"+name,[read(name),"text/javascript"]]),
      ...Object.entries(files).map(([name,bytes])=>["/probe/"+name,[bytes,"application/octet-stream"]]),
      ...Object.entries(libs).map(([name,bytes])=>["/lib/"+name,[bytes,"application/octet-stream"]])]);
    server=createServer((req,res)=>{
      const file=content.get(req.url);
      if(!file) return res.writeHead(404).end();
      res.writeHead(200,{"Content-Type":file[1],"Cross-Origin-Opener-Policy":"same-origin",
        "Cross-Origin-Embedder-Policy":"require-corp"}).end(file[0]);
    }).listen(0,"127.0.0.1");
    await once(server,"listening");
    chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage",
      "--disable-gpu","--dump-dom","--virtual-time-budget=30000","--user-data-dir="+join(work,"chrome"),
      "http://127.0.0.1:"+server.address().port+"/"],{stdio:["ignore","pipe","ignore"]});
    let output="";
    for await(const chunk of chrome.stdout) output+=chunk;
    assert.match(output,/<output id="result">PASS [^<]+<\/output>/,output);
    console.log("Chromium:",output.match(/<output[^>]+>PASS ([^<]+)/)[1]);
  }
} finally {
  chrome?.kill();
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:4,retryDelay:100});
}
