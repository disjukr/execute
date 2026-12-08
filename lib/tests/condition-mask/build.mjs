/* SPDX-License-Identifier: GPL-2.0-or-later */
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";
if (process.argv.length!==3) throw Error("Usage: build.mjs OUT");
const out=resolve(process.argv[2]), dir=mkdtempSync(join(tmpdir(),"condition-mask-amd64-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],dir);
function def(name,symbols) {
  writeFileSync(join(dir,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+symbols.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  const contract="api-ms-win-core-sysinfo-l1-2-0";
  def("kernel32",["GetModuleHandleW","GetProcAddress","SetLastError","GetLastError"]);
  def("kernelbase",["VerSetConditionMask"]);
  def(contract,["VerSetConditionMask"]);
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-c",join(import.meta.dirname,"guest.c"),"-o","guest.obj");
  mkdirSync(out,{recursive:true});
  for (const [name, lib] of [["condition-mask-direct","kernelbase"],["condition-mask-contract",contract]]) {
    const exe=name+".exe";
    run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed",
      "/timestamp:0","/out:"+exe,"guest.obj",lib+".lib","kernel32.lib");
    copyFileSync(join(dir,exe),join(out,exe));
  }
} finally {rmSync(dir,{recursive:true,force:true});}
