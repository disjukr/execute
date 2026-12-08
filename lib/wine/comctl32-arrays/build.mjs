import assert from "node:assert/strict";
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";

assert(process.argv[2], "usage: node lib/wine/comctl32-arrays/build.mjs ARTIFACT");
const result=resolve(process.argv[2]),work=mkdtempSync(join(tmpdir(),"execute-comctl-arrays-"));
const zig=process.env.ZIG ?? "zig",here=import.meta.dirname;
const run=(...args)=>runCommand([zig,...args],work);
try {
  writeFileSync(join(work,"kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\n"
    +"ExitProcess\nGetProcessHeap\nHeapAlloc\nHeapFree\nHeapReAlloc\n");
  run("dlltool","-m","i386:x86-64","-d","kernel32.def","-l","kernel32.lib");
  for (const input of ["arrays","probe"])
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      "-c",join(here,input+".c"),"-o",input+".obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:comctl32.dll","/implib:comctl32.lib","/def:"+join(here,"arrays.def"),
    "arrays.obj","kernel32.lib");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj","kernel32.lib","comctl32.lib");
  mkdirSync(result,{recursive:true});
  for (const name of ["comctl32.dll","probe.exe","arrays.obj"])
    copyFileSync(join(work,name),join(result,name));
} finally {
  rmSync(work,{recursive:true,force:true});
}
