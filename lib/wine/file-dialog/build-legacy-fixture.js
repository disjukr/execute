import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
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
  cc(join(here,"print-dialog.c"),"print-dialog.obj");
  for (const name of ["metadata","printer-profile"]) cc(join(here,"../print",name+".c"),name+".obj");
  writeFileSync(join(work,"user32.def"),"LIBRARY user32.dll\nEXPORTS\nGetDesktopWindow\nIsWindow\n");
  run("dlltool","-m","i386:x86-64","-d","user32.def","-l","user32.lib");
  run("lld-link","/machine:x64","/dll","/entry:Comdlg32Initialize","/nodefaultlib","/dynamicbase",
    "/out:"+join(out,"comdlg32.dll"),"/implib:comdlg32.lib","/def:"+join(here,"legacy-fixture.def"),
    "file-dialog.obj","comdlg32-common.obj","print-dialog.obj","metadata.obj","printer-profile.obj",
    "guest-gui.obj","kernel32.lib");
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
