import assert from "node:assert/strict";
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";
assert(process.argv[2],"usage: node lib/wine/comctl32-notify/build.mjs ARTIFACT");
const result=resolve(process.argv[2]),work=mkdtempSync(join(tmpdir(),"execute-comctl-notify-"));
const zig=process.env.ZIG ?? "zig",here=import.meta.dirname;
const run=(...args)=>runCommand([zig,...args],work);
function imports(dll,names) {
  writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}
try {
  imports("kernel32",["ExitProcess","GetCurrentProcessId","GetCurrentThreadId"]);
  imports("user32",["GetWindowThreadProcessId","IsWindowUnicode","GetDlgCtrlID","SendMessageW",
    "DefWindowProcW","RegisterClassW","CreateWindowExW","SetWindowLongPtrW","DestroyWindow"]);
  for (const name of ["notify","probe"])
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
      "-c",join(here,name+".c"),"-o",name+".obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:comctl32.dll","/implib:comctl32.lib","/def:"+join(here,"notify.def"),
    "notify.obj","kernel32.lib","user32.lib");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj","kernel32.lib","user32.lib","comctl32.lib");
  mkdirSync(result,{recursive:true});
  for (const name of ["comctl32.dll","probe.exe","notify.obj"])
    copyFileSync(join(work,name),join(result,name));
} finally {
  rmSync(work,{recursive:true,force:true});
}
