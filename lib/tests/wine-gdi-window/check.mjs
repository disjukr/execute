import assert from "node:assert/strict";
import {createHash} from "node:crypto";
import {spawn,execFileSync} from "node:child_process";
import {once} from "node:events";
import {existsSync,mkdtempSync,readFileSync,writeFileSync,rmSync} from "node:fs";
import {createServer} from "node:http";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {setTimeout as sleep} from "node:timers/promises";
import {readWorkerKernelThunks} from "../wine-gdi-dpi-overlay.mjs";

const [runtime,wine,mode]=process.argv.slice(2);
assert(runtime && wine && process.env.CHROME && (!mode || mode==="--expect-no-display-bridge"),
  "Usage: ZIG=zig CHROME=chromium node check.mjs RUNTIME PINNED_WINE_DLLS [--expect-no-display-bridge]");
const stage=resolve(runtime),work=mkdtempSync(join(tmpdir(),"execute-wine-gdi-window-"));
const get=name=>readFileSync(join(work,name));
const read=name=>readFileSync(join(stage,name));
const write=(name,data)=>writeFileSync(join(work,name),data);
const zig=(...args)=>execFileSync(process.env.ZIG ?? "zig",args,{cwd:work});
const link=(...args)=>zig("lld-link","/machine:x64","/nodefaultlib",...args);
const cc=(from,out)=>zig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
  "-Werror","-c",from,"-o",out);
const lib=(name,exports)=>{
  write(name+".def","LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
  zig("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
};
let server,chrome,socket;
try {
  const files={};
  for (const [name,sha] of Object.entries({
    gdi32:"85499663dbfcd7d05c702f2836e75aff4143c81f794ea624370c47e5382726fa",
    ntdll:"77fa5fc22e1c7ffe353bd2919005f4ea51a55c6c91262b8a0ca5a7b12e4f0706",
    win32u:"c0285199d6e66e21e1a6aa429c0a2565864ed9e09a2d4bde8e9806532fb2d3d5",
  })) {
    const key=name+".dll";
    files[key]=readFileSync(join(resolve(wine),name,"x86_64-windows",key));
    assert.equal(createHash("sha256").update(files[key]).digest("hex"),sha,key);
  }
  files["user32.dll"]=read("assets/user32"+(mode ? "" : "-wine-gdi-window-fixture")+".dll");
  files["kernelbase.dll"]=read("assets/kernelbase.dll");
  const wasm=read("assets/process.wasm"),module=new WebAssembly.Module(wasm);
  lib("user32",["RegisterClassW","CreateWindowExW","InvalidateRect","BeginPaint","EndPaint",
    "DestroyWindow","DefWindowProcW","DispatchMessageW"]);
  lib("gdi32",["CreateCompatibleDC","CreateDIBSection","SelectObject","DeleteDC","DeleteObject",
    "GetObjectW","GetCurrentObject","BitBlt","GdiAlphaBlend"]);
  lib("ntdll",["LdrDisableThreadCalloutsForDll","RtlEnterCriticalSection","RtlLeaveCriticalSection"]);
  lib("msvcrt",["_cputs"]);
  cc(join(import.meta.dirname,"fixture.c"),"fixture.obj");
  link("/entry:start","/subsystem:console","/fixed","/out:probe.exe",
    "fixture.obj","user32.lib","gdi32.lib","msvcrt.lib");
  const probe=get("probe.exe");
  assert.equal(probe.readUInt16LE(probe.readUInt32LE(0x3c)+4),0x8664);

  // Preserve the actual pinned GDI and NTDLL. Eager unused imports in the
  // matching fixture companions trap if called; no no-op success ABI.
  const gates=["GetCurrentThreadId","GetCurrentProcessId","GetLastError","SetLastError","GetProcessHeap","CloseHandle"];
  const forward=["FindResourceA","FindResourceW","SizeofResource","LoadResource","LockResource",
    "GetACP","MultiByteToWideChar","WideCharToMultiByte"];
  const trapOnly={
    advapi32:"RegCloseKey RegEnumValueW RegOpenKeyA RegOpenKeyW RegQueryValueExW",
    kernel32:"ConvertDefaultLocale CreateFileA CreateFileMappingA CreateFileMappingW CreateFileW DelayLoadFailureHook "+
      "FreeLibrary GetCPInfo GetFileSize GetFileSizeEx GetLocaleInfoW GetModuleHandleW "+
      "GetOEMCP GetProcAddress GetProfileStringW GetStringTypeW GetSystemDirectoryW GetTickCount GetVersion GlobalLock GlobalUnlock "+
      "HeapReAlloc HeapSize HeapValidate IsBadStringPtrA IsBadStringPtrW IsDBCSLeadByte IsDBCSLeadByteEx IsValidLocale "+
      "LoadLibraryW MapViewOfFile MulDiv RaiseException ReadFile ResolveDelayLoadedAPI UnmapViewOfFile WriteFile",
    ucrtbase:"__acrt_iob_func __stdio_common_vsprintf __stdio_common_vswprintf _assert _strdup _wcsicmp _wcsnicmp bsearch "+
      "calloc floor free fwrite getenv iswdigit malloc memchr memcmp memcpy memmove memset qsort realloc strchr strcmp "+
      "strcspn strlen strnlen strrchr wcscat wcschr wcscpy wcslen",
  };
  for (const [dll,symbols] of Object.entries(trapOnly)) {
    const names=symbols.split(/\s+/),exports=names.map((name,i)=>name+"=trap_"+i);
    let source=names.map((_,i)=>String.raw`void trap_${i}(void) { __asm__ volatile("ud2\n.long ${i}"); }`).join("\n");
    if (dll==="kernel32") {
      exports.push(...gates,"HeapAlloc","HeapFree","DisableThreadLibraryCalls","EnterCriticalSection","LeaveCriticalSection",
        ...forward.map(name=>name+"=kernelbase."+name));
      source+="\n__asm__("+JSON.stringify(readWorkerKernelThunks(module,gates,{fontHeap:true}))+");";
      source+=`__declspec(dllimport) long __stdcall LdrDisableThreadCalloutsForDll(void *);
        __declspec(dllimport) long __stdcall RtlEnterCriticalSection(void *);
        __declspec(dllimport) long __stdcall RtlLeaveCriticalSection(void *);
        void __stdcall EnterCriticalSection(void *cs) { RtlEnterCriticalSection(cs); }
        void __stdcall LeaveCriticalSection(void *cs) { RtlLeaveCriticalSection(cs); }
        int __stdcall DisableThreadLibraryCalls(void *instance) {
          return LdrDisableThreadCalloutsForDll(instance)>=0;
        }`;
    }
    write(dll+".c",source);
    write(dll+"-peer.def","LIBRARY "+dll+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
    cc(dll+".c",dll+".obj");
    link("/dll","/noentry","/def:"+dll+"-peer.def","/implib:"+dll+"-unused.lib",
      "/out:"+dll+".dll",dll+".obj","ntdll.lib");
    files[dll+".dll"]=get(dll+".dll");
  }

  const html=`<!doctype html><link rel="stylesheet" href="/style.css">
    <main class="execute-workarea" id="desktop"></main><output id="result">running</output>
    <script type="module">
    import {runProcessGroup} from "/process-group.js";
    const result=document.querySelector("#result"),display=document.querySelector("#desktop");
    try {
      const read=async name=>new Uint8Array(await (await fetch(name)).arrayBuffer());
      const baseURL=new URL("/assets/",location.href),prefix=["C:","GdiWindow",""].join(String.fromCharCode(92));
      const path=prefix+"probe.exe";
      const files={[path]:await read("/probe.exe")}, frames=[];
      for (const name of ${JSON.stringify(Object.keys(files))})
        files[prefix+name]=await read("/files/"+name);
      const wasm=await WebAssembly.compileStreaming(fetch("/assets/process.wasm"));
      const code=await runProcessGroup(wasm,files,path,bytes=>{
        const marker=new TextDecoder().decode(bytes).trim();
        if (!marker.startsWith("frame-")) return;
        // A surface frame was posted before this output by the same guest
        // Worker. Capture the actual canvas before the next GUI operation.
        const target=[...display.querySelectorAll("canvas")].find(c=>c.width>0 && c.height>0);
        frames.push(target ? {marker,w:target.width,h:target.height,
          rgba:Array.from(target.getContext("2d").getImageData(0,0,3,1).data)} : {marker,missing:true});
      },{baseURL,display,testWineGdiMemory:true});
      result.textContent=JSON.stringify({code,frames});
    } catch (error) { result.textContent=JSON.stringify({error:String(error)}); }
    </script>`;
  server=createServer((req,res)=>{
    try {
      const path=new URL(req.url,"http://127.0.0.1").pathname;
      const headers={"Cross-Origin-Opener-Policy":"same-origin","Cross-Origin-Embedder-Policy":"require-corp"};
      if (path==="/") return res.writeHead(200,{...headers,"Content-Type":"text/html"}).end(html);
      if (path==="/probe.exe") return res.writeHead(200,headers).end(probe);
      if (path.startsWith("/files/") && Object.hasOwn(files,path.slice(7)))
        return res.writeHead(200,headers).end(files[path.slice(7)]);
      if (path==="/process-group.js" || path==="/style.css" || /^\/assets\/[a-z0-9_.-]+$/.test(path)) {
        const kind={js:"text/javascript",wasm:"application/wasm",css:"text/css"}[path.split(".").at(-1)];
        const bytes=read(path.slice(1));
        return res.writeHead(200,{...headers,"Content-Type":kind ?? "application/octet-stream"}).end(bytes);
      }
      res.writeHead(404).end();
    } catch { if (!res.headersSent) res.writeHead(404); res.end(); }
  }).listen(0,"127.0.0.1");
  await once(server,"listening");
  const profile=join(work,"chrome");
  chrome=spawn(process.env.CHROME,["--headless","--no-sandbox","--disable-dev-shm-usage",
    "--remote-debugging-port=0","--user-data-dir="+profile,"about:blank"],{stdio:"ignore"});
  async function until(check) {
    for (let i=0;i<400;++i) {const found=await check();if (found) return found;await sleep(100);}
    throw Error("Timed out on Chromium full Wine GUI raster");
  }
  const portFile=join(profile,"DevToolsActivePort");
  await until(()=>existsSync(portFile));
  const port=readFileSync(portFile,"utf8").split("\n")[0];
  const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
  socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
  await new Promise((yes,no)=>{socket.onopen=yes;socket.onerror=no;});
  let seq=0;
  const pending=new Map();
  socket.onmessage=({data})=>{
    const reply=JSON.parse(data),cb=pending.get(reply.id);
    if (cb) {pending.delete(reply.id);cb(reply);}
  };
  const call=(method,params)=>new Promise((yes,no)=>{
    const id=++seq; pending.set(id,reply=>reply.error?no(reply.error):yes(reply.result));
    socket.send(JSON.stringify({id,method,params}));
  });
  await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port+"/"});
  const result=JSON.parse(await until(async()=>{
    const {result}=await call("Runtime.evaluate",{expression:"document.querySelector('#result')?.textContent",returnByValue:true});
    return result?.value!=="running" ? result?.value : null;
  }));
  if (mode) {
    assert.match(result.error,/Missing export DisplayBits in .*gdi32[.]dll/i);
    console.log("Expected default USER32 red with full GDI: "+result.error);
  } else {
    assert.equal(result.error,undefined);
    assert.equal(result.code,42,JSON.stringify(result));
    assert.deepEqual(result.frames,[
      {marker:"frame-first",w:40,h:32,rgba:[245,33,70,255,14,42,199,255,163,108,75,255]},
      {marker:"frame-resized",w:56,h:44,rgba:[53,208,11,255,0,0,0,255,0,0,0,255]},
    ]);
    console.log("Chromium actual HWND BeginPaint, full Wine BitBlt/AlphaBlend, EndPaint RGBA + resize: "+JSON.stringify(result));
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close"); chrome.kill(); await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
