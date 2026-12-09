/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

if (process.argv.length!==3) throw Error("Usage: node build.mjs OUTPUT");
const out=resolve(process.argv[2]), work=mkdtempSync(join(tmpdir(),"execute-import-retry-build-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],work);
function lib(name,exports) {
  writeFileSync(join(work,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  lib("kernel32",["ExitProcess","GetCommandLineW","GetLastError","GetModuleHandleW","GetProcAddress","LoadLibraryW","SetLastError"]);
  lib("msvcrt",["_cputs"]);
  const cc=(name,obj,...extra)=>run("cc","-target","x86_64-windows-gnu","-O2","-Werror","-ffreestanding",
    "-fno-builtin","-fno-stack-protector",...extra,"-c",join(import.meta.dirname,name+".c"),"-o",obj);
  const link=(...args)=>run("lld-link","/machine:x64","/subsystem:console","/nodefaultlib","/timestamp:0",...args);
  cc("b","b-good.obj","-DHAVE_RETRY_EXPORT=1");
  link("/dll","/dynamicbase","/entry:Entry","b-good.obj","/out:"+join(out,"retry-child.dll"),"/implib:retry-child.lib");
  cc("b","b-incomplete.obj","-DHAVE_RETRY_EXPORT=0");
  link("/dll","/dynamicbase","/entry:Entry","b-incomplete.obj","/out:"+join(out,"retry-child-incomplete.dll"),"/implib:retry-child-incomplete.lib");
  cc("a","a.obj");
  link("/dll","/dynamicbase","/entry:Entry","a.obj","retry-child.lib","/out:"+join(out,"retry-root.dll"),"/implib:retry-root.lib");
  cc("guest","guest.obj");
  link("/fixed","/entry:Start","guest.obj","kernel32.lib","msvcrt.lib","/out:"+join(out,"retry-probe.exe"));
} finally {rmSync(work,{recursive:true,force:true});}
