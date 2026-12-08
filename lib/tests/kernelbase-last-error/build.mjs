/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync,mkdtempSync,readFileSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {buildBuiltins,builtinExports,services} from "../../process/builtins-pe.js";
import {runCommand} from "../../build-tools.js";
import {buildGui} from "../../wine/dlls/build.js";

const [target,extra]=process.argv.slice(2);
if (!target || extra) throw Error("Usage: build.mjs OUTPUT");
const out=resolve(target), wine=resolve(import.meta.dirname,"../../../vendor/wine");
const work=mkdtempSync(join(tmpdir(),"execute-last-error-pe-"));
const zig=process.env.ZIG??"zig", run=(...args)=>runCommand([zig,...args],work);
function imports(name,exports,file=name) {
  writeFileSync(join(work,"fixture.def"),"LIBRARY "+name+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d","fixture.def","-l",file+".lib");
}
try {
  mkdirSync(out,{recursive:true});
  buildBuiltins(zig,wine,work);
  for (const dll of Object.keys(services)) imports(dll,builtinExports(dll));
  buildGui(zig,wine,work,out);
  const base=["GetLastError","SetLastError","GetCurrentDirectoryW"];
  imports("kernelbase",base,"fixture-kb");
  imports("kernel32",builtinExports("kernel32").filter(name=>!base.includes(name)),"fixture-k32");
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/entry:start","/subsystem:console","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","probe.obj","fixture-kb.lib","fixture-k32.lib","ntdll.lib");
  writeFileSync(join(out,"probe.exe"),readFileSync(join(work,"probe.exe")));
} finally { rmSync(work,{recursive:true,force:true}); }
