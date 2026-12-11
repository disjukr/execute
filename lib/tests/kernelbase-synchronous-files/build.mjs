/* SPDX-License-Identifier: GPL-2.0-or-later */
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

const [target,...extra]=process.argv.slice(2);
if (!target || extra.length) throw Error("Usage: build.mjs OUTPUT");
const out=resolve(target), work=mkdtempSync(join(tmpdir(),"execute-sync-file-fixtures-"));
const wine=process.env.WINE_SOURCE??resolve(import.meta.dirname,"../../../vendor/wine");
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],work);
const k32="kernel32", coreFile="api-ms-win-core-file-l1-1-0";
function imports(dll,file,names) {
  writeFileSync(join(work,file+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",file+".def","-l",file+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  const funcs=["CreateFileW","ReadFile","WriteFile"];
  imports(k32,"support",["GetModuleHandleW","GetProcAddress","GetCommandLineW","GetLastError","SetLastError","CloseHandle",
    "CreateEventW","CreateThread","SetEvent","Sleep","WaitForSingleObject"]);
  for (const [route,dll] of [["direct","kernelbase"],["contract",coreFile],["kernel32",k32]]) {
    imports(dll,route,funcs);
    run("cc","-target","x86_64-windows-gnu","-I"+join(wine,"include"),"-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector",...(dll===k32 ? ["-DEXECUTE_TEST_PLAIN_KERNEL32"] : []),"-c",
      join(import.meta.dirname,"guest.c"),"-o","guest.obj");
    const exe="sync-file-"+route+".exe";
    run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed",
      "/timestamp:0","/out:"+exe,"guest.obj","support.lib",route+".lib");
    copyFileSync(join(work,exe),join(out,exe));
  }
} finally {rmSync(work,{recursive:true,force:true});}
