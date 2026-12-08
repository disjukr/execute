/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

if (process.argv.length!==3) throw Error("usage: build.mjs OUT");
const out=resolve(process.argv[2]), work=mkdtempSync(join(tmpdir(),"execute-command-line-"));
const wine=process.env.WINE_SOURCE??resolve(import.meta.dirname,"../../../vendor/wine");
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],work);
function imports(dll,symbols){
  writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+symbols.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  imports("kernel32",["GetModuleHandleW","GetProcAddress","SetLastError","GetLastError","CreateThread",
    "WaitForSingleObject","GetExitCodeThread","CloseHandle","CreateProcessW","GetExitCodeProcess"]);
  imports("ntdll",["RtlGetCurrentPeb"]);
  run("cc","-target","x86_64-windows-gnu","-O2","-I"+join(wine,"include"),"-ffreestanding",
    "-fno-builtin","-fno-stack-protector","-Werror","-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  for (const [name,dll] of [["direct","kernelbase"],["api-set","api-ms-win-core-processenvironment-l1-1-0"]]){
    imports(dll,["GetCommandLineW"]);
    run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed",
      "/timestamp:0","/out:"+join(out,name+".exe"),"probe.obj",dll+".lib","kernel32.lib","ntdll.lib");
  }
} finally {
  rmSync(work,{recursive:true,force:true});
}
