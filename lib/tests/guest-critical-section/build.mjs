/* SPDX-License-Identifier: GPL-2.0-or-later */
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";
const [directory, flag]=process.argv.slice(2);
if (!directory || process.argv.length>4 || (flag && !["--spin","--wait","--enter"].includes(flag)))
  throw Error("Usage: build.mjs OUT [--spin|--wait|--enter]");
const spin=flag==="--spin", wait=flag==="--wait", enter=flag==="--enter";
const fixture=wait ? "guest-wait-single" : spin ? "guest-critical-section-spin" : enter ? "guest-critical-section-enter" : "guest-critical-section";
const out=resolve(directory), dir=mkdtempSync(join(tmpdir(),"guest-critical-section-amd64-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],dir);
function def(name,symbols) {
  writeFileSync(join(dir,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+symbols.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
const wine=process.env.WINE_SOURCE??resolve(import.meta.dirname,"../../../vendor/wine");
try {
  const contract="api-ms-win-core-synch-l1-1-0";
  def("kernel32",["GetModuleHandleW","GetProcAddress","SetLastError","GetLastError",
    "GetCurrentThreadId","GetCommandLineW",...(enter ? [] : ["EnterCriticalSection"]),"CreateThread","ResumeThread","WaitForSingleObject","GetExitCodeThread","CloseHandle"]);
  def("ntdll",["RtlGetCurrentPeb",...(enter ? ["RtlEnterCriticalSection"] : [])]);
  const imports=wait ? ["WaitForSingleObject"] :
    [spin ? "InitializeCriticalSectionAndSpinCount" : "InitializeCriticalSectionEx","LeaveCriticalSection",...(enter ? ["EnterCriticalSection"] : [])];
  def("kernelbase",imports);
  def(contract,imports);
  const variants=[["direct","kernelbase"],["contract",contract]];
  if (wait) variants.push(["kernel32","kernel32"]);
  mkdirSync(out,{recursive:true});
  for (const [name, lib] of variants) {
    const exe=fixture+"-"+name+".exe";
    const defines=spin ? ["-DEXECUTE_TEST_INIT_CS_SPIN"] :
      enter ? ["-DEXECUTE_TEST_ENTER_CS"] : name==="kernel32" ? ["-DEXECUTE_TEST_PLAIN_KERNEL32"] : [];
    run("cc","-target","x86_64-windows-gnu","-I"+join(wine,"include"),"-O2","-ffreestanding","-fno-builtin",
      "-fno-stack-protector",...defines,"-c",join(import.meta.dirname,wait ? "wait-guest.c" : "guest.c"),"-o","guest.obj");
    run("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/fixed",
      "/timestamp:0","/out:"+exe,"guest.obj",lib+".lib",...(lib==="kernel32" ? [] : ["kernel32.lib"]),"ntdll.lib");
    copyFileSync(join(dir,exe),join(out,exe));
  }
} finally {rmSync(dir,{recursive:true,force:true});}
