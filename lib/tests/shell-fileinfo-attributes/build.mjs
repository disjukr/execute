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
const work=mkdtempSync(join(tmpdir(),"execute-shell-fileinfo-pe-"));
const zig=process.env.ZIG??"zig", run=(...args)=>runCommand([zig,...args],work);
try {
  mkdirSync(out,{recursive:true});
  buildBuiltins(zig,wine,work);
  for (const dll of Object.keys(services)) {
    writeFileSync(join(work,"fixture.def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+builtinExports(dll).join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d","fixture.def","-l",dll+".lib");
  }
  buildGui(zig,wine,work,out);
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/entry:start","/subsystem:console","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","probe.obj","shell32.lib","kernel32.lib");
  writeFileSync(join(out,"probe.exe"),readFileSync(join(work,"probe.exe")));
} finally { rmSync(work,{recursive:true,force:true}); }
