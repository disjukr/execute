/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

if (process.argv.length!==3) throw Error("Usage: build.mjs OUTPUT");
const out=resolve(process.argv[2]), work=mkdtempSync(join(tmpdir(),"execute-ordinary-exit-build-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],work);
function lib(name, exports) {
  writeFileSync(join(work,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  lib("kernel32",["CloseHandle","CreateThread","ExitProcess","ExitThread","FlsAlloc","FlsFree",
    "FlsSetValue","GetCommandLineW","GetCurrentThread","GetCurrentThreadId","GetExitCodeThread",
    "GetModuleHandleW","GetProcAddress","LoadLibraryW","ResumeThread","WaitForSingleObject"]);
  lib("msvcrt",["_cputs"]);
  lib("ntdll",["RtlPcToFileHeader"]);
  for (const name of ["image","guest"])
    run("cc","-target","x86_64-windows-gnu","-O2","-Werror","-ffreestanding","-fno-builtin",
      "-fno-stack-protector","-fdeclspec","-U__declspec","-fno-emulated-tls","-c",
      join(import.meta.dirname,name+".c"),"-o",name+".obj");
  const link=(...args)=>run("lld-link","/machine:x64","/subsystem:console","/nodefaultlib","/timestamp:0",
    "kernel32.lib","msvcrt.lib",...args);
  link("/dll","/dynamicbase","/entry:Entry","/export:BindTrace","/export:RunOwned", "image.obj",
    "/out:"+join(out,"exit-order-helper.dll"),"/implib:"+join(work,"image.lib"));
  link("/fixed","/entry:Start","guest.obj","ntdll.lib","/out:"+join(out,"exit-order.exe"));
} finally {rmSync(work,{recursive:true,force:true});}
