import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, isAbsolute, join, resolve } from "node:path";
import { runInThisContext } from "node:vm";

assert(process.argv[2], "Usage: EXECUTE_MSVC_CL=cl.exe node lib/tests/ucrtbase-package/check-frame4.mjs RUNTIME [UCRT_DLL]");
const assets = resolve(process.argv[2], "assets");
const ucrt = resolve(process.argv[3] ?? join(assets, "ucrtbase.dll"));
const fixture = name => join(import.meta.dirname, "../fixtures", name);
const cl = process.env.EXECUTE_MSVC_CL ?? "cl.exe";
const libcmt = process.env.EXECUTE_MSVC_LIBCMT ??
  (isAbsolute(cl) ? resolve(dirname(cl), "../../../lib/x64/libcmt.lib") : "libcmt.lib");
const work = mkdtempSync(join(tmpdir(), "execute-frame4-"));
try {
  const run = (program,...args) => execFileSync(program,args,{cwd:work,stdio:"inherit"});
  const zig = (...args) => run(process.env.ZIG ?? "zig",...args);
  for (const [dll,names] of [
    ["kernel32",["ExitProcess","GetCommandLineW","RtlUnwind"]],
    ["ntdll",["RtlUnwindEx"]],
    ["ucrtbase",["__C_specific_handler","__CxxFrameHandler4","__std_terminate","_CxxThrowException","free"]],
  ]) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    zig("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  zig("cc","-target","x86_64-windows-gnu","-O1","-fms-extensions","-fexceptions","-funwind-tables",
    "-ffreestanding","-c",fixture("rtl-unwind-finally.c"),"-o","finally.obj");
  zig("cc","-target","x86_64-windows-msvc","-c",fixture("rtl-unwind-finally.S"),"-o","entry.obj");
  const compileMsvc = (object,source) => run(cl,"/nologo","/O2","/EHs","/GS-","/GR-","/Zl","/d2FH4",
    "/c","/Fo"+object,source);
  compileMsvc("cxx.obj",fixture("rtl-unwind-cxx.cpp"));
  compileMsvc("throw.obj",join(import.meta.dirname,"frame4-throw.cpp"));
  zig("lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
    "/out:probe.exe","entry.obj","finally.obj","cxx.obj","kernel32.lib","ntdll.lib","ucrtbase.lib");
  zig("lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib",
    "/out:throw.exe","throw.obj","kernel32.lib","ucrtbase.lib",libcmt);
  const probe = readFileSync(join(work,"probe.exe"));
  const throwing = readFileSync(join(work,"throw.exe"));
  assert(probe.includes(Buffer.from("__CxxFrameHandler4\0")),"MSVC must emit compressed FH4 metadata");
  assert(throwing.includes(Buffer.from("__CxxFrameHandler4\0")) &&
    throwing.includes(Buffer.from("_CxxThrowException\0")),"MSVC must emit real typed throws and catches");
  const read = name => readFileSync(join(assets,name));
  const execute = runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"]
    .map(read).join("\n")+"\nrunExecutable");
  const core = new WebAssembly.Module(read("process.wasm"));
  const libraries = {"kernelbase.dll":read("kernelbase.dll"),"ucrtbase.dll":readFileSync(ucrt)};
  for (const commandLine of ["extended-unwind","unwind"])
    assert.equal(execute(core,probe,()=>{},{commandLine,libraries}),42,commandLine);
  assert.equal(execute(core,throwing,()=>{},{commandLine:"throw",libraries}),42,"typed HRESULT and int catch with cleanup");
  assert.equal(execute(core,throwing,()=>{},{commandLine:"x",libraries})>>>0,0xe06d7363,"unhandled C++ status");
  console.log("PASS MSVC FH4 typed catches, C/C++ cleanup, and unhandled exception code");
} finally {
  rmSync(work,{recursive:true,force:true});
}
