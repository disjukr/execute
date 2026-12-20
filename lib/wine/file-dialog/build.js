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
const tests=resolve(here,"../../tests/file-dialog");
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
  importLibrary("shell32",["SHCreateItemFromParsingName","SHGetKnownFolderPath",
    "SHParseDisplayName","ILFree","SHGetPathFromIDListW","SHBrowseForFolderW","SHBrowseForFolderA"]);
  importLibrary("user32",["IsWindow","SendMessageW"]);
  cc(join(here,"file-dialog.c"),"file-dialog.obj");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:comdlg32.dll","/implib:comdlg32.lib","/def:"+join(here,"file-dialog.def"),
    "file-dialog.obj","guest-gui.obj","kernel32.lib");
  for (const [source,name] of [["fixture.c","file-dialog-fixture"],["browser-fixture.c","file-dialog-browser"],
                              ["events-fixture.c","file-dialog-events"],["browse-fixture.c","browse-folder-browser"]]) {
    cc(join(tests,source),name+".obj");
    run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+name+".exe",name+".obj","comdlg32.lib","kernel32.lib","shell32.lib","user32.lib");
    copyFileSync(join(work,name+".exe"),join(out,name+".exe"));
  }
  // A separate explicit activation-context resource, never an executable default
  // manifest. The unique module name must not mask a guest's comdlg32.dll.
  importLibrary("ntdll",["RtlCreateActivationContext","RtlActivateActivationContext",
    "RtlDeactivateActivationContext","RtlGetActiveActivationContext","RtlReleaseActivationContext",
    "RtlFindActivationContextSectionGuid"]);
  copyFileSync(join(tests,"activation.manifest"),join(work,"file-dialog-activation.manifest"));
  copyFileSync(join(tests,"activation-baseline.manifest"),join(work,"file-dialog-baseline.manifest"));
  writeFileSync(join(work,"file-dialog-activation.rc"),
    '1 24 "file-dialog-baseline.manifest"\n2 24 "file-dialog-activation.manifest"\n');
  run("rc","/fo","file-dialog-activation.res","file-dialog-activation.rc");
  cc(join(tests,"activation.c"),"file-dialog-activation.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/manifest:no","/out:file-dialog-activation.exe","file-dialog-activation.obj",
    "file-dialog-activation.res","kernel32.lib","ntdll.lib","shell32.lib");
  copyFileSync(join(work,"file-dialog-activation.exe"),join(out,"file-dialog-activation.exe"));
  copyFileSync(join(work,"comdlg32.dll"),join(out,"comdlg32.dll"));
} finally { rmSync(work,{recursive:true,force:true}); }
