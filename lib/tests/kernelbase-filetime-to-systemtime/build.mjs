/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";
const [target,...extra]=process.argv.slice(2);
if(!target||extra.length) throw Error("Usage: build.mjs OUTPUT");
const zig=process.env.ZIG??"zig", out=resolve(target);
const work=mkdtempSync(join(tmpdir(),"execute-filetime-fixture-"));
const run=(...args)=>runCommand([zig,...args],work);
function imports(name,dll,names){
  writeFileSync(join(work,name+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-c",join(import.meta.dirname,"guest.c"),"-o","guest.obj");
  imports("last-error","kernel32",["GetLastError","SetLastError"]);
  for(const [route,dll] of [["direct","kernelbase"],["contract","api-ms-win-core-timezone-l1-1-0"]]){
    imports(route,dll,["FileTimeToSystemTime"]);
    run("lld-link","/machine:x64","/subsystem:console","/entry:start","/nodefaultlib","/fixed","/timestamp:0",
      "/out:"+join(out,"filetime-systemtime-"+route+".exe"),"guest.obj","last-error.lib",route+".lib");
  }
} finally {rmSync(work,{recursive:true,force:true});}
