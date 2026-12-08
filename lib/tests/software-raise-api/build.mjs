/* SPDX-License-Identifier: GPL-2.0-or-later */
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";
if (process.argv.length!==3) throw Error("Usage: build.mjs OUT");
const out=resolve(process.argv[2]), dir=mkdtempSync(join(tmpdir(),"execute-real-raise-api-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],dir);
function def(name,symbols) {
  writeFileSync(join(dir,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+symbols.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  const contract="api-ms-win-core-errorhandling-l1-1-0";
  def(contract,["SetUnhandledExceptionFilter","UnhandledExceptionFilter","RaiseException"]);
  const heap="api-ms-win-core-heap-l1-1-0";
  def(heap,["HeapQueryInformation"]);
  def("kernel32",["ExitProcess","GetCommandLineW","GetCurrentThreadId","GetModuleHandleW",
    "GetProcAddress","GetProcessHeap","GetCurrentProcess","GetCurrentThread","CreateThread","WaitForSingleObject","CloseHandle"]);
  def("ntdll",["RtlLookupFunctionEntry","RtlRaiseException"]);
  def("msvcrt",["_cputs"]);
  for (const file of ["guest.c","language.S"]) run("cc","-target","x86_64-windows-gnu","-O2",
    "-ffreestanding","-fno-builtin","-fno-stack-protector","-fomit-frame-pointer",
    "-fno-optimize-sibling-calls","-c",join(import.meta.dirname,file),"-o",file+".obj");
  const exe="execute-software-raise-api.exe";
  run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed","/timestamp:0",
      "/out:"+exe,"guest.c.obj","language.S.obj",contract+".lib",heap+".lib","kernel32.lib","ntdll.lib","msvcrt.lib");
  mkdirSync(out,{recursive:true});
  copyFileSync(join(dir,exe),join(out,exe));
} finally {rmSync(dir,{recursive:true,force:true});}
