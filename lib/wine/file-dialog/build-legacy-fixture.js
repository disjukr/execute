import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { buildBuiltins, builtinExports } from "../../process/builtins-pe.js";
import { runCommand } from "../../build-tools.js";

const here=import.meta.dirname;
const out=resolve(process.argv[2] ?? "./build/legacy-file-dialog");
const work=mkdtempSync(join(tmpdir(),"execute-legacy-file-dialog-"));
const zig=process.env.ZIG ?? "zig";
const wine=resolve(process.env.EXECUTE_TEST_WINE_DIR ?? join(here,"../../../vendor/wine"));
const run=(...args)=>runCommand([zig,...args],work);
const cc=(source,object,...flags)=>run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding",
  "-fno-builtin","-fno-stack-protector",...flags,"-c",source,"-o",object);
try {
  build();
} finally { rmSync(work,{recursive:true,force:true}); }

function build() {
  mkdirSync(out,{recursive:true});
  buildBuiltins(zig,wine,work);
  writeFileSync(join(work,"kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\n"+builtinExports("kernel32").join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d","kernel32.def","-l","kernel32.lib");
  cc(join(here,"file-dialog.c"),"file-dialog.obj","-DEXECUTE_COMDLG_COMBINED","-DEXECUTE_COMDLG_LEGACY");
  cc(join(here,"../dlls/comdlg32-common.c"),"comdlg32-common.obj");
  const palette=readFileSync(join(wine,"dlls/comdlg32/colordlg.c"),"utf8")
    .match(/static const COLORREF predefcolors\[6\]\[8\]\s*=[\s\S]*?\};/);
  if (!palette) throw Error("Missing Wine common dialog color palette");
  writeFileSync(join(work,"wine-colors.inc"),palette[0]+"\n");
  cc(join(here,"color-dialog.c"),"color-dialog.obj","-iquote",work,"-iquote",join(wine,"include"));
  run("rc","/I",join(wine,"include"),"/fo","color-dialog.res","--",join(here,"color-dialog.rc"));
  cc(join(here,"print-dialog.c"),"print-dialog.obj");
  for (const name of ["metadata","printer-profile"]) cc(join(here,"../print",name+".c"),name+".obj");
  for (const dll of ["user32","gdi32","shlwapi"])
    run("dlltool","-m","i386:x86-64","-d",join(here,"../dlls",dll+".def"),"-l",dll+".lib");
  run("lld-link","/machine:x64","/dll","/entry:Comdlg32Initialize","/nodefaultlib","/dynamicbase",
    "/out:"+join(out,"comdlg32.dll"),"/implib:comdlg32.lib","/def:"+join(here,"legacy-fixture.def"),
    "file-dialog.obj","comdlg32-common.obj","print-dialog.obj","metadata.obj","printer-profile.obj",
    "color-dialog.obj","color-dialog.res","guest-gui.obj","kernel32.lib",
    "/delayload:user32.dll","/delayload:gdi32.dll","/delayload:shlwapi.dll",
    "user32.lib","gdi32.lib","shlwapi.lib");
  if (process.argv.includes("--runtime-only")) {
    return;
  }
  cc(join(here,"../../tests/file-dialog/print-fixture.c"),"print-fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(out,"print-file-dialog.exe"),"print-fixture.obj","comdlg32.lib","kernel32.lib","user32.lib");
  for (const [filename,flags] of [["legacy-file-dialog.exe",[]],["legacy-file-dialog-browser.exe",["-DLEGACY_BROWSER"]]]) {
    cc(join(here,"../../tests/file-dialog/legacy-fixture.c"),"legacy-fixture.obj",...flags);
    run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(out,filename),"legacy-fixture.obj","comdlg32.lib","kernel32.lib");
  }
}
