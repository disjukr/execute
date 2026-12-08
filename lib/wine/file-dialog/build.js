// Build the explicit opt-in capsule and its direct activation fixture.
// Deliberately not part of the standard library build.
import { copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { buildBuiltins, builtinExports } from "../../process/builtins-pe.js";
import { runCommand } from "../../build-tools.js";

const here=import.meta.dirname;
const out=resolve(process.argv[2] ?? "./build/file-dialog");
const zig=process.env.ZIG ?? "zig";
const work=mkdtempSync(join(tmpdir(),"execute-file-dialog-"));
const wine=resolve(here,"../../../vendor/wine");
const test=resolve(here,"../../tests/file-dialog/fixture.c");
const run=(...args)=>runCommand([zig,...args],work);
function importLibrary(name, symbols) {
  writeFileSync(join(work,name+".def"),"LIBRARY "+name+".dll\nEXPORTS\n"+symbols.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
}
function cc(source,output) {
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin",
    "-fno-stack-protector","-c",source,"-o",output);
}
try {
  mkdirSync(out,{recursive:true});
  buildBuiltins(zig,wine,work);
  importLibrary("kernel32",builtinExports("kernel32"));
  importLibrary("shell32",["SHCreateItemFromParsingName"]);
  cc(join(here,"file-dialog.c"),"file-dialog.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:comdlg32.dll","/implib:comdlg32.lib","/def:"+join(here,"file-dialog.def"),
    "file-dialog.obj","guest-gui.obj","kernel32.lib");
  cc(test,"file-dialog-fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:file-dialog-fixture.exe","file-dialog-fixture.obj","comdlg32.lib","kernel32.lib","shell32.lib");
  for (const asset of ["comdlg32.dll","file-dialog-fixture.exe"])
    copyFileSync(join(work,asset),join(out,asset));
} finally { rmSync(work,{recursive:true,force:true}); }
