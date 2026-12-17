/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {spawn,execFileSync} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {createServer} from "node:http";
import {stripTypeScriptTypes} from "node:module";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {setTimeout as delay} from "node:timers/promises";
import {runInThisContext} from "node:vm";

const [runtime,crt=runtime && join(runtime,"assets","ucrtbase.dll")]=process.argv.slice(2);
assert(runtime && crt && process.env.CHROME,"Usage: CHROME=chromium node lib/tests/ucrtbase-package/check-file.mjs RUNTIME [UCRT_DLL]");
const work=mkdtempSync(join(tmpdir(),"execute-ucrt-file-fixture-"));
const call=(...args)=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work,stdio:"inherit"});
function def(dll,names){
  writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
  call("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}
def("kernel32",["ExitProcess","CreateFileW","SetStdHandle","CloseHandle","GetLastError","SetFileTime",
  "SetLastError","TryEnterCriticalSection","LeaveCriticalSection",
  "SetFileAttributesW","GetFileAttributesW","CopyFile2","GetFileTime","GetSystemTimeAsFileTime",
  "GetSystemTimePreciseAsFileTime","CreateHardLinkW","GetFileInformationByHandle","GetFileInformationByHandleEx",
  "DeleteFileW"]);
def("msvcrt",["fopen"]);
def("ucrtbase",["_wfsopen","_fsopen","_lock_file","_unlock_file","setvbuf","_get_stream_buffer_pointers",
  "fwrite","fputc","__stdio_common_vfprintf","fflush","fgetpos","fseek","fgetc","ungetc","_fseeki64",
  "fsetpos","fputwc","fgetwc","ungetwc","fclose","fread","__acrt_iob_func","_errno","wctype",
  "_read","_write","_close","_pipe","_dup","_set_invalid_parameter_handler"]);
def("api-ms-win-crt-private-l1-1-0",["_o__wrename","_o__wrmdir","_o__fileno","_o__get_osfhandle","_o__setmode",
  "_o__isctype","_o__resetstkoflw","_o__wfopen_s","_o_iswupper","_o_wmemmove_s"]);
call("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-D_UCRT=","-c",
  join(import.meta.dirname,"file-fixture.c"),"-o","probe.obj");
call("lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib","/out:probe.exe",
  "probe.obj","kernel32.lib","msvcrt.lib","ucrtbase.lib","api-ms-win-crt-private-l1-1-0.lib");
const asset=file=>readFileSync(join(runtime,"assets",file));
const html=`<!doctype html><output></output><script type="module">
import {runProcessGroup} from "/process-group.js";
import {guestFiles} from "/guest-files.js";
import {memoryFileSystem} from "/file-system.js";
const out=document.querySelector("output"),baseURL=new URL("/assets/",location.href);
const read=async path=>new Uint8Array(await(await fetch(path)).arrayBuffer());
try{
 const app="C:\\\\Fixture\\\\package-file-test.exe";
 const target="c:\\\\fixture\\\\data.bin";
 const inputs={[app]:await read("/probe.exe"),"kernelbase.dll":await read("/assets/kernelbase.dll"),
   "ucrtbase.dll":await read("/assets/ucrtbase.dll")};
 const separator=String.fromCharCode(92);
 const neighbor=name=>target.slice(0,target.lastIndexOf(separator)+1)+name;
 const memory=memoryFileSystem({[neighbor("occupied.bin")]:new Uint8Array([3])});
 memory.createDirectory(neighbor("empty"));
 const files=guestFiles(memory);
 const requests=[]; const request=files.request.bind(files); files.request=async(pid,event)=>{const status=await request(pid,event); if(event.op.startsWith("fileGet")||event.op.startsWith("fileSet"))requests.push([event,status]);return status;};
 const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
 const code=await runProcessGroup(wasm,inputs,app,()=>{},{baseURL,display:document.body,guestFiles:files,
   statFile:memory.stat.bind(memory)});
 out.textContent=JSON.stringify({code,data:[...memory.readFile(neighbor("renamed.bin")) ?? []],
   occupied:[...memory.readFile(neighbor("occupied.bin")) ?? []],
   hasOriginal:!!memory.stat(target),hasEmptyDirectory:!!memory.stat(neighbor("empty")),
   ...(code===42?{}:{requests})},(_,value)=>typeof value==="bigint"?value.toString():value);
}catch(e){out.textContent=JSON.stringify({error:String(e)});}
</script>`;
const pages=new Map([["/",[html,"text/html; charset=utf-8"]],
  ["/stream-stretch.js",[readFileSync(new URL("../../browser/stream-stretch.js",import.meta.url)),"text/javascript"]],
  ["/openal.js",[readFileSync(new URL("../../browser/openal.js",import.meta.url)),"text/javascript"]],
  ["/process-group.js",[readFileSync(new URL("../../browser/process-group.js",import.meta.url)),"text/javascript"]],
  ["/guest-files.js",[stripTypeScriptTypes(readFileSync(new URL("../../browser/guest-files.ts",import.meta.url),"utf8")),"text/javascript"]],
  ["/directory-query.ts",[stripTypeScriptTypes(readFileSync(new URL("../../browser/directory-query.ts",import.meta.url),"utf8")),"text/javascript"]],
  ["/file-system.js",[stripTypeScriptTypes(readFileSync(new URL("../../browser/file-system.ts",import.meta.url),"utf8"))
    .replace("./windows-path.ts","./windows-path.js"),"text/javascript"]],
  ["/windows-path.js",[stripTypeScriptTypes(readFileSync(new URL("../../browser/windows-path.ts",import.meta.url),"utf8")),"text/javascript"]],
  ["/assets/kernelbase.dll",[asset("kernelbase.dll"),"application/octet-stream"]],
  ["/assets/ucrtbase.dll",[readFileSync(crt),"application/octet-stream"]],
  ["/probe.exe",[readFileSync(join(work,"probe.exe")),"application/octet-stream"]]]);
for(const file of ["process-services.js","threads.js","pe.js","api-set-schema.js","run.js",
  "process-worker.js","server-worker.js","process.wasm","process-server.wasm"])
  pages.set("/assets/"+file,[asset(file),file.endsWith(".wasm")?"application/wasm":"text/javascript"]);
const server=createServer((req,res)=>{
  const entry=pages.get(req.url);
  if (!entry) { if (req.url!=="/favicon.ico") console.error("Missing test resource",req.url); return res.writeHead(404).end(); }
  res.writeHead(200,{"Content-Type":entry[1],"Cross-Origin-Opener-Policy":"same-origin",
    "Cross-Origin-Embedder-Policy":"require-corp"}).end(entry[0]);
});
const profile=mkdtempSync(join(tmpdir(),"execute-synchronous-file-browser-"));
let chrome,socket;
async function wait(probe){
  for(let i=0;i<400;i++){const result=await probe();if(result)return result;await delay(100);}
  throw Error("Timed out waiting for the synthetic guest file test");
}
try{
  await new Promise((ok,fail)=>{server.once("error",fail);server.listen(0,"127.0.0.1",ok);});
  chrome=spawn(process.env.CHROME,["--headless","--disable-background-networking","--remote-debugging-port=0",
    "--user-data-dir="+profile,"http://127.0.0.1:"+server.address().port+"/"],{stdio:"ignore"});
  const active=join(profile,"DevToolsActivePort");
  const port=await wait(()=>existsSync(active)&&readFileSync(active,"utf8").split("\n")[0]);
  const browserPages=await(await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(browserPages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await new Promise((ok,fail)=>{socket.onopen=ok;socket.onerror=fail;});
  let id=0;const pending=new Map();
  socket.onmessage=({data})=>{const msg=JSON.parse(data);pending.get(msg.id)?.(msg.result);pending.delete(msg.id);};
  const result=JSON.parse(await wait(async()=>{
    const requestId=++id;
    const reply=new Promise(ok=>pending.set(requestId,ok));
    socket.send(JSON.stringify({id:requestId,method:"Runtime.evaluate",params:{
      expression:'document.querySelector("output")?.textContent',returnByValue:true}}));
    return (await reply)?.result?.value;
  }));
  assert.deepEqual(result,{code:42,data:[97,98,99,52,50,177,3,178,3],occupied:[3],
    hasOriginal:false,hasEmptyDirectory:false},JSON.stringify(result));
  console.log("PASS legacy FILE locking, binary and text stdio, descriptor and pipe translation, rename, timestamps, attributes, CopyFile2 and precise time");
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close");chrome.kill();await closed;
  }
  if (server.listening) await new Promise(ok=>server.close(ok));
  rmSync(profile,{recursive:true,force:true,maxRetries:4,retryDelay:100});
  rmSync(work,{recursive:true,force:true});
}
