// An opt-in test: point to unmodified AMD64 Wine DLL build directories in
// EXECUTE_PINNED_GDI_DLL_DIRS (path-delimited, each containing dll-name/
// x86_64-windows/dll-name.dll). Do not provide a native Windows DLL directory.
// Set EXECUTE_WINE_GDI_DPI_FIXTURE_OUTPUT_DIR to an existing empty directory
// to retain just the deterministic opt-in pair, never the trap companions.
import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { createHash } from "node:crypto";
import { once } from "node:events";
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { delimiter, join, resolve } from "node:path";
import { setTimeout as sleep } from "node:timers/promises";
import { runInThisContext } from "node:vm";
import { addWineGdiDpiExports, configurePinnedWineBidiTrace, readWorkerKernelThunks } from "./wine-gdi-dpi-overlay.mjs";
import { addCatalogFixtureWorkers, verifyCatalogWorkers } from "./wine-gdi-catalog-fixture.mjs";

const out=resolve(process.argv[2]);
const dllDirs=(process.env.EXECUTE_PINNED_GDI_DLL_DIRS ?? "").split(delimiter).filter(Boolean);
assert.ok(dllDirs.length, "Provide pinned Wine build directories");
const zig=process.env.ZIG ?? "zig";
const requireCatalog=process.argv.includes("--require-catalog");
const wasm=readFileSync(join(out,"assets/process.wasm")),module=new WebAssembly.Module(wasm);
const testCatalog=WebAssembly.Module.exports(module).some(exp=>exp.name==="testWineGdiCatalogBegin");
if (requireCatalog) assert.ok(testCatalog,"Build with --with-wine-gdi-catalog-fixture for the catalog verification");
const work=mkdtempSync(join(tmpdir(),"execute-wine-gdi-fixture-"));
const workerKernel=["CreateThread","WaitForSingleObject","GetExitCodeThread","CloseHandle",
  "CreateProcessW","GetExitCodeProcess"];
const leaseKernel=["CreateFileW","ReadFile","GetCommandLineW","GetCurrentProcessId","GetCurrentThreadId"];
const leaseExports=["ReadFontFixtureLease","DropFontFixtureLease"];
const imports=[
  ["gdi32",["CreateCompatibleDC","DeleteDC","GetObjectType","GetMapMode","GetStockObject",
    "CreateDIBSection","SelectObject","GetDCDpiScaleValue","CreateDPIScaledDIBSection",
    "GetObjectW","GetCurrentObject","AddFontMemResourceEx","RemoveFontMemResourceEx",
    "CreateFontIndirectW","GetTextMetricsW","GetFontData","GetGlyphIndicesW","GetGlyphOutlineW","GetTextFaceW","GetTextExtentPoint32W","GetTextExtentPointI","TextOutW","ExtTextOutW","SetBkMode","GetBkColor","GetTextColor","SetBkColor","SetTextColor","BitBlt","GdiAlphaBlend"]],
  ["ntdll",["NtProtectVirtualMemory","LdrDisableThreadCalloutsForDll",
    "NtCreateSection","NtMapViewOfSection","NtUnmapViewOfSection","NtClose"]],
  ["win32u",["NtGdiDeleteObjectApp","NtGdiSelectBitmap","NtGdiCreateDIBSection",
    "NtGdiGetDCDword","NtGdiCreateCompatibleDC","NtGdiExtGetObjectW","NtGdiGetDCObject","NtGdiSelectFont","NtGdiGetTextExtentExW","NtGdiExtTextOutW","NtGdiGetAndSetDCDword"]],
  ["kernel32",[...workerKernel,...leaseKernel]],
  ["execute-font-lease",leaseExports],
];

function verify(run, core, image, files, transfers) {
  const assertion=(ok,message)=>{ if (!ok) throw Error(message); };
  function launch(namespace,commandLine,backing,candidates=files,executable=image) {
    let next=1;
    const handles=new Map();
    return run(core,executable,()=>{},{
      commandLine,wineGdiMemoryNamespace:namespace,wineGdiMemoryFixtureBacking:backing,
      request(message) {
        if (message.op==="libraryOpen") {
          const name=message.name.toLowerCase(), bytes=candidates[name];
          if (!bytes) return {status:2};
          const path="C:\\ExecuteWineGui\\"+name;
          new Uint16Array(message.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
          const handle=next++;
          handles.set(handle,bytes);
          return {status:0,values:[handle,bytes.length,path.length]};
        }
        if (message.op==="libraryRead") {
          new Uint8Array(message.buffer).set(handles.get(message.handle).subarray(message.offset,message.offset+message.count));
          return {status:0,values:[message.count]};
        }
        if (message.op==="libraryClose") {
          handles.delete(message.handle);
          return {status:0,values:[]};
        }
        if (message.op===7) return {status:0,values:[message.timeout]};
        throw Error("Unexpected fixture request "+message.op);
      },
    });
  }
  let red;
  try { launch(undefined,""); } catch (e) { red=e.message; }
  assertion(/Pulmu event 1 at win32u[.]dll\+0x/.test(red ?? ""),
    "Default route must remain unbound: "+red);
  // Same PE and service code but no Wine identity. Never expose these services
  // to an ordinary host-loaded DLL even with the diagnostic opt-in.
  const unmarked=new Uint8Array(files["win32u.dll"]);
  unmarked[0x50]=1;
  let hostRed;
  try { launch(1,"|d",undefined,{...files,"win32u.dll":unmarked}); } catch (e) { hostRed=e.message; }
  assertion(/Pulmu event 1 at win32u[.]dll\+0x/.test(hostRed ?? ""),
    "Non-Wine module must remain unbound: "+hostRed);
  const foreign=launch(1,"|e");
  assertion((foreign & 0x007f0000)===0x00410000,"Expected a real memory DC: "+foreign);
  const foreignBitmap=launch(1,"|b");
  assertion((foreignBitmap & 0x007f0000)===0x00090000,"Expected a real DIB: "+foreignBitmap);
  for (const [namespace,command] of [[2,"|x"+foreign+","+foreignBitmap],[1,""]]) {
    const code=launch(namespace,command);
    assertion(code===42,"Pinned Wine GDI memory fixture exit: "+code);
  }
  for (const [mode,backing] of [["|d",undefined],["|s",[2,2,4,4]]]) {
    const code=launch(1,mode,backing);
    assertion(code===42,"Pinned Wine GDI DPI fixture "+mode+" exit: "+code);
  }
  const foreignSection=launch(1,"|k");
  assertion((foreignSection & 0x60000000)===0x40000000,"Expected a real native section: "+foreignSection);
  for (const command of ["|m","|r"+foreignSection,"|o"]) {
    const code=launch(1,command);
    assertion(code===42,"Pinned Wine section DIB fixture "+command+" exit: "+code);
  }
  const foreignFont=launch(1,"|h");
  assertion((foreignFont & 0x007f0000)===0x000a0000,"Expected a real logical font: "+foreignFont);
  for (const command of ["|f","|g","|u","|a","|l","|j","|z","|y"+foreignFont]) {
    const code=launch(2,command);
    assertion(code===42,"Pinned Wine selected font fixture "+command+" exit: "+code);
  }
  // Unhandled UD2 reaches the guest exception dispatcher. Change only the
  // expected trap to INT3 and require its distinct status to prove the RVA.
  const diagnostic=launch(2,"|v");
  assertion((diagnostic>>>0)===0xc000001d,"Expected the BIDI debug dependency: "+diagnostic);
  const probe=new Uint8Array(files["kernel32.dll"]);
  const pe=new DataView(probe.buffer);
  const nt=pe.getUint32(60,true);
  const sections=nt+24+pe.getUint16(nt+20,true);
  let trap;
  for (let i=0;i<pe.getUint16(nt+6,true);i++) {
    const section=sections+40*i;
    const offset=0x1214-pe.getUint32(section+12,true);
    if (offset>=0 && offset+2<=pe.getUint32(section+16,true))
      trap=pe.getUint32(section+20,true)+offset;
  }
  assertion(trap!==undefined && probe[trap]===15 && probe[trap+1]===11,"Missing kernel32 BIDI trap");
  probe[trap]=0xcc;
  assertion((launch(2,"|v",undefined,{...files,"kernel32.dll":probe})>>>0)===0x80000003,
    "Unexpected BIDI debug call site");
  const extent=launch(2,"|v",undefined,{...files,"gdi32.dll":files["gdi32-bidi-quiet.dll"]});
  assertion(extent===42,"Configured full Wine public BIDI extent fixture exit: "+extent);
  const textOut=launch(2,"|t"+foreign,undefined,{...files,"gdi32.dll":files["gdi32-bidi-quiet.dll"]});
  assertion(textOut===42,"Configured full Wine public TextOutW fixture exit: "+textOut);
  for (const [operation,app] of transfers) {
    const code=launch(3,"",undefined,{...files,"gdi32.dll":files["gdi32-unmodified.dll"]},app);
    assertion(code===42,"Pinned Wine "+operation+" fixture exit: "+code);
  }
  return "full-wine-gdi-memory-selected-face-outline-extent-raster-bitblt-alpha:42";
}

let server,chrome,socket;
try {
  for (const [dll,names] of imports) {
    writeFileSync(join(work,dll+".def"), "LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    execFileSync(zig,["dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib"],{cwd:work});
  }
  const authoredFont=readFileSync(join(import.meta.dirname,"fixtures/execute-metrics.ttf"));
  writeFileSync(join(work,"authored-metrics-font.inc"),"static BYTE authored_font[]={"+
    Array.from(authoredFont).join(",")+"};\n");
  const outlineFont=readFileSync(join(import.meta.dirname,"fixtures/execute-quadratic-outline.ttf"));
  writeFileSync(join(work,"authored-outline-font.inc"),"static BYTE outline_font[]={"+
    Array.from(outlineFont).join(",")+"};\n");
  const obj=join(work,"gdi-memory.obj"),exe=join(work,"gdi-memory.exe");
  execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-c",
    "-I",work,join(import.meta.dirname,"fixtures/wine-gdi-memory.c"),"-o",obj],{cwd:work});
  execFileSync(zig,["lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib",
    "/fixed","/out:"+exe,obj,"gdi32.lib","ntdll.lib","win32u.lib"],{cwd:work});
  const file=readFileSync(exe);
  let catalogExe;
  if (testCatalog) {
    assert.ok(process.env.CHROME,"Scoped Wine GDI catalog fixture requires Chromium and a real Worker");
    const fixtures=join(import.meta.dirname,"fixtures");
    const peer=join(work,"execute-font-catalog.dll");
    catalogExe=join(work,"font-catalog.exe");
    for (const [name,defines] of [["peer",["-DEXECUTE_CATALOG_PEER"]],["app",[]]])
      execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",...defines,
        "-I",work,"-c",join(fixtures,"wine-gdi-catalog.c"),"-o",join(work,"font-catalog-"+name+".obj")],{cwd:work});
    execFileSync(zig,["lld-link","/machine:x64","/dll","/entry:DllMain","/nodefaultlib","/out:"+peer,
      "font-catalog-peer.obj","gdi32.lib","win32u.lib"],{cwd:work});
    execFileSync(zig,["lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
      "/out:"+catalogExe,"font-catalog-app.obj","execute-font-catalog.lib"],{cwd:work});
  }
  const transfers=[];
  for (const operation of ["bitblt","alpha"]) {
    const image=join(work,operation+".exe"),object=operation+".obj";
    execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      ...(operation==="alpha" ? ["-DTEST_ALPHA"] : []),"-c",
      join(import.meta.dirname,"fixtures/wine-gdi-rectangle-transfer.c"),"-o",object],{cwd:work});
    execFileSync(zig,["lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib",
      "/fixed","/out:"+image,object,"gdi32.lib","ntdll.lib","win32u.lib"],{cwd:work});
    transfers.push([operation,readFileSync(image)]);
  }
  const workerObj=join(work,"gdi-worker.obj"),workerExe=join(work,"gdi-worker.exe");
  execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
    "-DEXECUTE_PROCESS_WORKER_TEST","-I",work,"-c",join(import.meta.dirname,"fixtures/wine-gdi-memory.c"),
    "-o",workerObj],{cwd:work});
  execFileSync(zig,["lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib",
    "/fixed","/out:"+workerExe,workerObj,"gdi32.lib","ntdll.lib","win32u.lib","kernel32.lib"],{cwd:work});
  const files={};
  for (const name of ["gdi32","ntdll","win32u"]) {
    const path=dllDirs.map(dir=>join(dir,name,"x86_64-windows",name+".dll")).find(existsSync);
    assert.ok(path, "Missing pinned "+name+".dll");
    files[name+".dll"]=readFileSync(path);
    assert.equal(files[name+".dll"].subarray(0x40,0x50).toString(),"Wine builtin DLL", name);
    console.log("Unmodified Wine",name+".dll",createHash("sha256").update(files[name+".dll"]).digest("hex"));
  }
  // This separate in-memory fixture copy sets two pinned Wine channel
  // metadata flags; the actual DPI peer handoff below remains byte-identical.
  files["gdi32-bidi-quiet.dll"]=addWineGdiDpiExports(configurePinnedWineBidiTrace(files["gdi32.dll"]));
  // Preserve the full frontend except for two fixture-only forwarded exports.
  files["gdi32-unmodified.dll"]=files["gdi32.dll"];
  files["gdi32.dll"]=addWineGdiDpiExports(files["gdi32.dll"]);
  const dpiObject=join(work,"dpi-peer.obj"),dpiDll=join(work,"execute-wine-gdi-dpi.dll");
  const dpiDefs=join(work,"dpi-peer.def");
  writeFileSync(dpiDefs,"LIBRARY execute-wine-gdi-dpi.dll\nEXPORTS\nGetDCDpiScaleValue\nCreateDPIScaledDIBSection\n");
  execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
    join(import.meta.dirname,"fixtures/wine-gdi-dpi-peer.c"),"-o",dpiObject,"-c"],{cwd:work});
  execFileSync(zig,["lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
    "/timestamp:0","/def:"+dpiDefs,"/out:"+dpiDll,dpiObject,"gdi32.lib","win32u.lib"],{cwd:work});
  files["execute-wine-gdi-dpi.dll"]=readFileSync(dpiDll);
  // This optional isolated diagnostic handoff never includes trap modules.
  const output=process.env.EXECUTE_WINE_GDI_DPI_FIXTURE_OUTPUT_DIR;
  for (const name of ["gdi32.dll","execute-wine-gdi-dpi.dll"]) {
    console.log("Fixture-only DPI PE", name, createHash("sha256").update(files[name]).digest("hex"));
    if (output) writeFileSync(join(output,name),files[name],{flag:"wx"});
  }
  // The full Wine GDI32 carries eager imports for its complete
  // surface, including printing and registry. These fixture-only companions
  // trap if any such unrelated import is executed (or if a helper unexpectedly
  // expands the exercised scope). Its genuine DllMain gets the actual pinned
  // Wine NTDLL implementation of DisableThreadLibraryCalls.
  const trapOnly={
    advapi32:"RegCloseKey RegEnumValueW RegOpenKeyA RegOpenKeyW RegQueryValueExW",
    kernel32:"ConvertDefaultLocale CreateFileA CreateFileMappingA CreateFileMappingW CreateFileW DelayLoadFailureHook " +
      "EnterCriticalSection FindResourceW FreeLibrary GetACP GetCPInfo GetFileSize GetFileSizeEx GetLocaleInfoW GetModuleHandleW " +
      "GetOEMCP GetProcAddress GetProfileStringW GetStringTypeW GetSystemDirectoryW GetTickCount GetVersion GlobalLock GlobalUnlock " +
      "HeapReAlloc HeapSize IsBadStringPtrA IsBadStringPtrW IsDBCSLeadByte IsDBCSLeadByteEx IsValidLocale " +
      "LeaveCriticalSection LoadLibraryW LoadResource LockResource MapViewOfFile MulDiv MultiByteToWideChar RaiseException " +
      "ReadFile ResolveDelayLoadedAPI UnmapViewOfFile WideCharToMultiByte WriteFile",
    ucrtbase:"__acrt_iob_func __stdio_common_vsprintf __stdio_common_vswprintf _assert _strdup _wcsicmp _wcsnicmp bsearch calloc " +
      "floor free fwrite getenv iswdigit malloc memchr memcmp memcpy memmove memset qsort realloc strchr strcmp strcspn strlen " +
      "strnlen strrchr wcscat wcschr wcscpy wcslen",
    user32:"GetDpiForSystem",
  };
  for (const [name,traps] of Object.entries(trapOnly)) {
    const companion=join(work,name+".dll");
    const source=join(work,name+"-trap.c"), object=join(work,name+"-trap.obj");
    const symbols=traps.split(/\s+/);
    const exports=symbols.map((symbol,i)=>symbol+"=unused_"+i);
    // Distinct instruction bytes ensure the linker cannot alias symbol RVAs.
    let text=symbols.map((symbol,i)=>
      `void unused_${i}(void) { __asm__ volatile("ud2\\n.long ${i}"); }`).join("\n");
    if (name==="kernel32") {
      exports.push("DisableThreadLibraryCalls",...workerKernel,"HeapAlloc","HeapFree");
      text+="\n__asm__("+JSON.stringify(readWorkerKernelThunks(module,workerKernel,{fontHeap:true}))+");";
      text+=`__declspec(dllimport) long __stdcall LdrDisableThreadCalloutsForDll(void *);
        int __stdcall DisableThreadLibraryCalls(void *instance) {
          return LdrDisableThreadCalloutsForDll(instance)>=0;
        }`;
    }
    const defs=join(work,name+"-trap.def");
    writeFileSync(source,text);
    writeFileSync(defs,"LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
    execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
      "-c",source,"-o",object],{cwd:work});
    execFileSync(zig,["lld-link","/machine:x64","/dll","/noentry","/nodefaultlib",
      "/def:"+defs,"/out:"+companion,"/implib:"+name+"-trap-unused.lib",object,"ntdll.lib"],{cwd:work});
    files[name+".dll"]=readFileSync(companion);
  }
  const appExe=join(work,"font-lease-app.exe");
  if (process.env.CHROME) {
    const fixtures=join(import.meta.dirname,"fixtures");
    for (const name of ["peer","app"]) {
      execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-c",
        join(fixtures,"wine-gdi-lease-"+name+".c"),"-o",join(work,"font-lease-"+name+".obj")],{cwd:work});
    }
    const leaseDll=join(work,"execute-font-lease.dll");
    execFileSync(zig,["lld-link","/machine:x64","/dll","/entry:DllMain","/nodefaultlib",
      "/out:"+leaseDll,"font-lease-peer.obj","kernel32.lib","gdi32.lib"],{cwd:work});
    execFileSync(zig,["lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed",
      "/out:"+appExe,"font-lease-app.obj","kernel32.lib","gdi32.lib","win32u.lib","execute-font-lease.lib"],{cwd:work});
    files["execute-font-lease.dll"]=readFileSync(leaseDll);

    // The standard fixture's trap positions and DPI handoff must stay
    // unchanged. Only the scoped lease worker gets actual guest file gates.
    const workerNames=[...workerKernel,...leaseKernel];
    const unused=trapOnly.kernel32.split(/\s+/).filter(name=>!workerNames.includes(name));
    const exports=unused.map((symbol,j)=>symbol+"=unused_"+j)
      .concat(["DisableThreadLibraryCalls",...workerNames,"HeapAlloc","HeapFree"]);
    let source=unused.map((symbol,j)=>
      String.raw`void unused_${j}(void) { __asm__ volatile("ud2\n.long ${j}"); }`).join("\n");
    source+="\n__asm__("+JSON.stringify(readWorkerKernelThunks(module,workerNames,{fontHeap:true}))+");";
    source+=`__declspec(dllimport) long __stdcall LdrDisableThreadCalloutsForDll(void *);
      int __stdcall DisableThreadLibraryCalls(void *instance) {
        return LdrDisableThreadCalloutsForDll(instance)>=0;
      }`;
    writeFileSync(join(work,"kernel32-lease.def"),"LIBRARY kernel32.dll\nEXPORTS\n"+exports.join("\n")+"\n");
    writeFileSync(join(work,"kernel32-lease.c"),source);
    execFileSync(zig,["cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-c",
      "kernel32-lease.c","-o","kernel32-lease.obj"],{cwd:work});
    execFileSync(zig,["lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/def:kernel32-lease.def",
      "/out:kernel32-lease.dll","kernel32-lease.obj","ntdll.lib"],{cwd:work});
    files["kernel32-lease.dll"]=readFileSync(join(work,"kernel32-lease.dll"));
  }
  if (testCatalog) files["execute-font-catalog.dll"]=readFileSync(join(work,"execute-font-catalog.dll"));
  const scripts=["process-services.js","pe.js","api-set-schema.js","run.js"];
  const run=runInThisContext(scripts.map(name=>readFileSync(join(out,"assets",name),"utf8")).concat("runExecutable").join("\n"));
  const result=verify(run,module,file,files,transfers);
  console.log("Node/Wasm",result);
  if (process.env.CHROME) {
    const routes=new Map([["/process.wasm",[wasm,"application/wasm"]],["/probe.exe",[file,"application/octet-stream"]]]);
    for (const [operation,app] of transfers) routes.set("/"+operation+".exe",[app,"application/octet-stream"]);
    routes.set("/gdi-worker.exe",[readFileSync(workerExe),"application/octet-stream"]);
    routes.set("/font-lease-app.exe",[readFileSync(appExe),"application/octet-stream"]);
    routes.set("/lease-source.ttf",[outlineFont,"application/octet-stream"]);
    for (const name of ["process-group.js","process-worker.js","server-worker.js","threads.js",
        "process-server.wasm",...scripts]) {
      const path=name==="process-group.js" ? name : join("assets",name);
      routes.set("/"+path,[readFileSync(join(out,path)),name.endsWith(".wasm") ?
        "application/wasm" : "text/javascript"]);
    }
    for (const [name,data] of Object.entries(files)) routes.set("/"+name,[data,"application/octet-stream"]);
    for (const name of scripts) routes.set("/"+name,[readFileSync(join(out,"assets",name)),"text/javascript"]);
    if (testCatalog) addCatalogFixtureWorkers(routes,key=>routes.get(key)[0],
      file=>readFileSync(join(import.meta.dirname,"fixtures",file)),readFileSync(catalogExe));
    const html=`<!doctype html><output id="result">Running</output>
      ${scripts.map(name=>'<script src="/'+name+'"></script>').join("")}
      <script type="module">
      import {runProcessGroup} from "/process-group.js";
      (async()=>{
        try {
          const read=async name=>new Uint8Array(await (await fetch("/"+name)).arrayBuffer());
          const files=Object.fromEntries(await Promise.all(${JSON.stringify(Object.keys(files))}.map(async name=>[name,await read(name)])));
          const module=await WebAssembly.compileStreaming(fetch("/process.wasm"));
          const transfers=await Promise.all(["bitblt","alpha"].map(async name=>[name,await read(name+".exe")]));
          const direct=(${verify})(runExecutable,module,await read("probe.exe"),files,transfers);
          const prefix="C:\\\\ExecuteWineGui\\\\";
          const guestExe=prefix+"gdi-worker.exe";
          const workerFiles=Object.fromEntries(Object.entries(files).map(([k,v])=>[prefix+k,v]));
          workerFiles[guestExe]=await read("gdi-worker.exe");
          const baseURL=new URL("/assets/",location.href);
          const run=(testWineGdiMemory,mode)=>runProcessGroup(module,workerFiles,guestExe,()=>{},{
            baseURL,testWineGdiMemory,commandLine:mode,display:document.body,
          });
          let red;
          try {await run(false,"|d");} catch (e) {red=String(e);}
          if (!/Pulmu event 1 at win32u[.]dll\\+0x/.test(red ?? ""))
            throw Error("Unassociated Worker unexpectedly bound: "+red);
          const section=await run(true,"|m");
          if (section!==42) throw Error("Initial Worker section fixture exit: "+section);
          const font=await run(true,"|f");
          if (font!==42) throw Error("Initial Worker selected font fixture exit: "+font);
          const worker=await run(true,"|w");
          if (worker!==42) throw Error("Initial Worker ownership fixture exit: "+worker);
          for (const [operation,app] of transfers) {
            const guest=prefix+operation+".exe";
            const code=await runProcessGroup(module,{...workerFiles,[guest]:app,
              [prefix+"gdi32.dll"]:files["gdi32-unmodified.dll"]},guest,()=>{},{
              baseURL,testWineGdiMemory:true,display:document.body,
            });
            if (code!==42) throw Error("Initial Worker "+operation+" fixture exit: "+code);
          }
          const leaseApp=await read("font-lease-app.exe"),authored=await read("lease-source.ttf");
          const app=prefix+"font-lease-app.exe";
          const leaseFiles={...workerFiles,[app]:leaseApp,
            [prefix+"gdi32.dll"]:files["gdi32-bidi-quiet.dll"],
            [prefix+"kernel32.dll"]:files["kernel32-lease.dll"]};
          const namePath=name=>("C:/FontJob/"+name).replaceAll("/",String.fromCharCode(92)).toLowerCase();
          const digest=input=>input.reduce((hash,v)=>Math.imul(hash^v,16777619)>>>0,2166136261);
          async function leaseScenario(kind,sid) {
            const order=[],pids=new Set(),started=new Set(),live=new Map();
            let next=0x40004001,problem,delivered=0;
            const leaseOpen=namePath("FixtureLease"),entry=namePath("AppStarted"),
                  ack=namePath("ConsumerProof");
            function expect(condition,message) { if (!condition) throw Error(kind+":"+message); }
            const guestFiles={
              async request(pid,q) {
                try {
                  pids.add(pid);
                  expect(Number.isInteger(pid) && pid>0 && started.has(pid),"Unassigned guest process ID");
                  if (q.op==="fileOpen") {
                    const path=q.path.toLowerCase();
                    expect(q.access===0x80000000 && q.mode===3,"Fixture may read only");
                    let payload=new Uint8Array(0);
                    if (path===leaseOpen) {
                      expect(!order.length,"Direct lease request must be first");
                      order.push("lease");
                      if (kind==="absent") return {status:2};
                      // Independent browser task supplies data. It neither
                      // waits for nor depends on loader/app-entry completion.
                      const event=new MessageChannel();
                      await new Promise(resolve=>{
                        event.port1.onmessage=resolve;
                        event.port2.postMessage(null);
                      });
                      event.port1.close(); event.port2.close();
                      expect(order.join(",")==="lease","Entry raced lease delivery");
                      const bytes=kind==="malformed" ? authored.slice(0,14) : authored;
                      payload=new Uint8Array(20+bytes.length);
                      const header=new DataView(payload.buffer);
                      header.setUint32(0,0x314c4746,true);
                      header.setUint32(4,kind==="foreign-sid" ? sid+1 : sid,true);
                      header.setUint32(8,kind==="foreign-pid" ? pid+1 : pid,true);
                      header.setUint32(12,bytes.length,true);
                      header.setUint32(16,digest(bytes),true);
                      payload.set(bytes,20);
                      ++delivered;
                    } else if (path===entry) {
                      expect(order.join(",")===(kind==="absent" ? "lease" : "lease,read,lease-close"),
                             "App main ran before real attach/lease close: "+order);
                      order.push("entry");
                    } else if (path===ack) {
                      expect(kind==="valid" && order.at(-1)==="entry","Readiness ack without face realization");
                      order.push("ink");
                    } else return {status:2};
                    const handle=next; next+=4;
                    live.set(handle,{payload,offset:0,path,pid});
                    return {status:0,values:[handle,payload.length]};
                  }
                  const opened=live.get(q.handle);
                  expect(opened && opened.pid===pid,"Cross-process or stale file handle");
                  if (q.op==="fileBeginRead") {
                    expect(opened.path===leaseOpen && !opened.offset && q.count===8193,"Unexpected guest read");
                    order.push("read");
                    opened.offset=opened.payload.length;
                    return {status:0,bytes:opened.payload.slice()};
                  }
                  if (q.op==="fileClose") {
                    if (opened.path===leaseOpen) order.push("lease-close");
                    live.delete(q.handle);
                    return {status:0};
                  }
                  throw Error("Unexpected fixture file operation "+q.op);
                } catch (issue) { problem??=issue; return {status:5}; }
              },
              release() {},
            };
            const shown=document.createElement("section");
            document.body.append(shown);
            try {
              const outcome=await runProcessGroup(module,leaseFiles,app,()=>{},{
                baseURL,testWineGdiMemory:true,commandLine:"|"+sid,display:shown,guestFiles,
                onShellEvent(event) {
                  if (event.kind==="processStarted" && event.path.toLowerCase()===app.toLowerCase())
                    started.add(event.pid);
                },
              });
              if (problem) throw problem;
              expect(outcome===(kind==="valid" ? 42 : 43),"Initial Worker exit "+outcome);
              expect(started.size===1 && pids.size===1 && !live.size,"Unexpected PID or live handles");
              expect(delivered===(kind==="absent" ? 0 : 1) &&
                order.join(",")===(kind==="absent" ? "lease,entry" :
                  kind==="valid" ? "lease,read,lease-close,entry,ink" : "lease,read,lease-close,entry"),
                "Invalid guest lease marker order: "+order);
            } finally { shown.remove(); }
          }
          // Scope each explicit temporary lease to this browser guest only
          // and prove a fresh valid realization after the two bad leases.
          for (const [kind,sid] of [["valid",2491],["absent",2492],["malformed",2493],
                                   ["foreign-sid",2494],["foreign-pid",2495],["valid",2496]])
            await leaseScenario(kind,sid);
          const catalog=${testCatalog ? `await (${verifyCatalogWorkers})(read,prefix,workerFiles,
            files["kernel32-lease.dll"],baseURL,(catalogFiles,app,options)=>
              runProcessGroup(module,catalogFiles,app,()=>{},options))` : '""'};
          document.querySelector("#result").textContent=direct+" worker-owner:42 worker-bitblt:42 worker-alpha:42 worker-font-lease:42"+catalog;
        } catch(e) {document.querySelector("#result").textContent=String(e);}
      })();</script>`;
    routes.set("/",[html,"text/html"]);
    server=createServer((req,res)=>{
      const route=routes.get(req.url);
      if (!route) {res.writeHead(404).end();return;}
      res.writeHead(200,{"Content-Type":route[1],"Cross-Origin-Opener-Policy":"same-origin",
        "Cross-Origin-Embedder-Policy":"require-corp"}).end(route[0]);
    });
    await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
    chrome=spawn(process.env.CHROME,["--headless=new","--no-first-run","--remote-debugging-port=0",
      "--user-data-dir="+work,"about:blank"],{stdio:"ignore"});
    async function wait(fn) {
      for (let i=0;i<350;++i) {const val=await fn();if(val)return val;await sleep(100);}
      throw Error("Timed out waiting for Chromium fixture");
    }
    const active=join(work,"DevToolsActivePort");
    await wait(()=>existsSync(active));
    const port=readFileSync(active,"utf8").split("\n")[0];
    const pages=await (await fetch("http://127.0.0.1:"+port+"/json")).json();
    socket=new WebSocket(pages.find(page=>page.type==="page").webSocketDebuggerUrl);
    await new Promise((resolve,reject)=>{socket.onopen=resolve;socket.onerror=reject;});
    let seq=0;const pending=new Map();
    socket.onmessage=e=>{const msg=JSON.parse(e.data);pending.get(msg.id)?.(msg.result);pending.delete(msg.id);};
    function call(method,params) {
      const id=++seq;
      return new Promise(resolve=>{pending.set(id,resolve);socket.send(JSON.stringify({id,method,params}));});
    }
    await call("Page.navigate",{url:"http://127.0.0.1:"+server.address().port});
    const browser=await wait(async()=>{
      const answer=await call("Runtime.evaluate",{expression:"document.querySelector('#result')?.textContent",returnByValue:true});
      const text=answer?.result?.value;
      return text && text!=="Running" ? text : null;
    });
    assert.equal(browser,result+" worker-owner:42 worker-bitblt:42 worker-alpha:42 worker-font-lease:42"+(testCatalog ? " worker-font-catalog:42/44" : ""));
    console.log("Chromium",browser);
  }
} finally {
  socket?.close();
  if (chrome && chrome.exitCode===null && chrome.signalCode===null) {
    const closed=once(chrome,"close");
    chrome.kill();
    await closed;
  }
  server?.close();
  rmSync(work,{recursive:true,force:true,maxRetries:3,retryDelay:100});
}
