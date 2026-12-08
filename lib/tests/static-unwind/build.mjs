/* SPDX-License-Identifier: GPL-2.0-or-later */
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";
if (process.argv.length!==3) throw Error("Usage: build.mjs OUT");
const out=resolve(process.argv[2]), dir=mkdtempSync(join(tmpdir(),"static-unwind-amd64-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],dir);
function def(name,symbols) {
  writeFileSync(join(dir,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+symbols.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  def("kernel32",["ExitProcess","GetCommandLineW","FlsAlloc","FlsSetValue","FlsFree"]);
  def("ntdll",["RtlCaptureContext","RtlLookupFunctionEntry","NtProtectVirtualMemory"]);
  def("msvcrt",["_cputs"]);
  for (const name of ["guest.c","frames.S"]) run("cc","-target","x86_64-windows-gnu","-O2",
    "-ffreestanding","-fno-builtin","-fno-stack-protector","-fno-optimize-sibling-calls","-fomit-frame-pointer","-c",join(import.meta.dirname,name),"-o",name+".obj");
  const exe="execute-static-unwind-fixture.exe";
  run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed","/timestamp:0",
    "/out:"+exe,"guest.c.obj","frames.S.obj","kernel32.lib","ntdll.lib","msvcrt.lib");
  mkdirSync(out,{recursive:true});
  copyFileSync(join(dir,exe),join(out,exe));
} finally {rmSync(dir,{recursive:true,force:true});}
