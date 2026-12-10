/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

if (process.argv.length!==3) throw Error("Usage: build.mjs OUTPUT");
const out=resolve(process.argv[2]), work=mkdtempSync(join(tmpdir(),"execute-ordinary-loader-attach-build-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],work);
function lib(name, exports) {
  writeFileSync(join(work,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  lib("kernel32",["CloseHandle","CreateProcessW","CreateThread","ExitProcess","GetCommandLineW","GetCurrentThread",
    "GetCurrentThreadId","GetExitCodeProcess","GetExitCodeThread","GetLastError","GetModuleHandleA","GetModuleHandleW",
    "LoadLibraryW","GetProcAddress","SetLastError","WaitForSingleObject"]);
  lib("msvcrt",["_cputs"]);
  const cc=(name,obj,...extra)=>run("cc","-target","x86_64-windows-gnu","-O2","-Werror","-ffreestanding",
    "-fno-builtin","-fno-stack-protector",...extra,"-c",join(import.meta.dirname,name+".c"),"-o",obj);
  const link=(...args)=>run("lld-link","/machine:x64","/subsystem:console","/nodefaultlib","/timestamp:0",...args);
  for (const [name,reject] of [["attach-reject",1],["attach-control",0]]) {
    cc("image",name+".obj","-DREJECT_PROCESS_ATTACH="+reject);
    link("/dll","/dynamicbase","/entry:Entry",name+".obj",...(reject ? [] : ["kernel32.lib"]),"/out:"+join(out,name+".dll"),"/implib:"+join(work,name+".lib"));
  }
  cc("guest","guest.obj");
  link("/fixed","/entry:Start","guest.obj","kernel32.lib","msvcrt.lib","/out:"+join(out,"attach-fixture.exe"));
  cc("breakpoint","breakpoint.obj","-funwind-tables","-fomit-frame-pointer");
  link("/fixed","/entry:Start","breakpoint.obj","kernel32.lib","msvcrt.lib","/out:"+join(out,"breakpoint.exe"));
} finally {rmSync(work,{recursive:true,force:true});}
