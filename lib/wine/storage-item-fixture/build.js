/* SPDX-License-Identifier: GPL-2.0-or-later */
import { copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { buildBuiltins } from "../../process/builtins-pe.js";
import { runCommand } from "../../build-tools.js";

if (process.argv.length!==3) throw Error("Pass the opt-in proof output path");
const here=import.meta.dirname,out=resolve(process.argv[2]);
const work=mkdtempSync(join(tmpdir(),"execute-storage-item-build-"));
const zig=process.env.ZIG ?? "zig";
const run=(...args)=>runCommand([zig,...args],work);
function def(dll,entries,imports=true) {
  writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+entries.join("\n")+"\n");
  if(imports) run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}
function cc(file,out) {
  run("cc","-target","x86_64-windows-gnu","-O2","-DUNICODE","-D_UNICODE","-ffreestanding",
    "-fno-builtin","-fno-stack-protector","-c",file,"-o",out);
}
try {
  mkdirSync(out,{recursive:true});
  buildBuiltins(zig,resolve(here,"../../../vendor/wine"),work);
  def("kernel32",["GetProcessHeap","HeapAlloc","HeapFree"]);
  def("combase",["CoTaskMemAlloc","CoTaskMemFree","WindowsCreateString","WindowsGetStringRawBuffer","WindowsDeleteString"]);
  const provider="execute-guest-storage-item-fixture";
  def(provider,["ExecuteCreateGuestStorageItemFixture","ExecuteGuestStorageItemFixtureLiveCount"],false);
  cc(join(here,"storage-item.c"),"item.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase","/timestamp:0",
    "/out:"+provider+".dll","/implib:"+provider+".lib","/def:"+provider+".def",
    "item.obj","guest-gui.obj","kernel32.lib","combase.lib");
  cc(resolve(here,"../../tests/storage-item-fixture/guest.c"),"guest.obj");
  run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/timestamp:0","/fixed",
    "/out:execute-guest-storage-item-fixture.exe","guest.obj",provider+".lib","combase.lib");
  for (const ext of [".dll",".exe"]) copyFileSync(join(work,provider+ext),join(out,provider+ext));
} finally { rmSync(work,{recursive:true,force:true}); }
