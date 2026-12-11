import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runInThisContext } from "node:vm";

assert(process.argv[2], "Usage: EXECUTE_MSVC_CL=cl.exe node lib/tests/ucrtbase-package/check-frame4.mjs RUNTIME [UCRT_DLL]");
const assets = resolve(process.argv[2], "assets");
const ucrt = resolve(process.argv[3] ?? join(assets, "ucrtbase.dll"));
const fixture = name => join(import.meta.dirname, "../fixtures", name);
const work = mkdtempSync(join(tmpdir(), "execute-frame4-"));
try {
  const run = (program,...args) => execFileSync(program,args,{cwd:work,stdio:"inherit"});
  const zig = (...args) => run(process.env.ZIG ?? "zig",...args);
  for (const [dll,names] of [
    ["kernel32",["ExitProcess","GetCommandLineW","RtlUnwind"]],
    ["ntdll",["RtlUnwindEx"]],
    ["ucrtbase",["__C_specific_handler","__CxxFrameHandler4","__std_terminate"]],
  ]) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  zig("cc","-target","x86_64-windows-gnu","-O1","-fms-extensions","-fexceptions","-funwind-tables",
    "-ffreestanding","-c",fixture("rtl-unwind-finally.c"),"-o","finally.obj");
  zig("cc","-target","x86_64-windows-msvc","-c",fixture("rtl-unwind-finally.S"),"-o","entry.obj");
  run(process.env.EXECUTE_MSVC_CL ?? "cl.exe","/nologo","/O2","/EHs","/GS-","/GR-","/Zl","/d2FH4",
    "/c","/Focxx.obj",fixture("rtl-unwind-cxx.cpp"));
  zig("lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
    "/out:probe.exe","entry.obj","finally.obj","cxx.obj","kernel32.lib","ntdll.lib","ucrtbase.lib");
  const probe = readFileSync(join(work,"probe.exe"));
  assert(probe.includes(Buffer.from("__CxxFrameHandler4\0")),"MSVC must emit compressed FH4 metadata");
  const read = name => readFileSync(join(assets,name));
  const execute = runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"]
    .map(read).join("\n")+"\nrunExecutable");
  const core = new WebAssembly.Module(read("process.wasm"));
  const libraries = {"kernelbase.dll":read("kernelbase.dll"),"ucrtbase.dll":readFileSync(ucrt)};
  for (const commandLine of ["extended-unwind","unwind"])
    assert.equal(execute(core,probe,()=>{},{commandLine,libraries}),42,commandLine);
  console.log("PASS MSVC FH4 C++ destructor and C finally cleanup with both Wine unwind entries");
} finally {
  rmSync(work,{recursive:true,force:true});
}
