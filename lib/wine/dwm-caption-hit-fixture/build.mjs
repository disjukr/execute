import assert from "node:assert/strict";
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";
import {buildBuiltins} from "../../process/builtins-pe.js";
const [target,wine,profile]=process.argv.slice(2);
assert(target&&wine&&(!profile||profile==="--matrix"||profile==="--matrix-caption-only"),
  "usage: ZIG=zig node build.mjs OUTPUT PINNED_WINE_SOURCE [--matrix|--matrix-caption-only]");
const out=resolve(target),work=mkdtempSync(join(tmpdir(),"execute-caption-fixture-build-"));
const zig=process.env.ZIG??"zig";
const run=(...args)=>runCommand([zig,...args],work);
function imports(dll,names) {
  writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}
function cc(source,obj,...flags) {
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror",...flags,"-c",source,"-o",obj);
}
try {
  mkdirSync(out,{recursive:true});
  buildBuiltins(zig,resolve(wine),work);
  imports("kernelbase",["RegGetValueW"]);
  const dllSource=resolve(import.meta.dirname,"../dlls");
  cc(join(dllSource,"dwmapi.c"),"hit.obj","-DEXECUTE_TEST_DWM_CAPTION_HIT",
    ...(profile==="--matrix"?["-DEXECUTE_TEST_DWM_OWNED_CLOAK_REASON"]:[]));
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/timestamp:0","/dynamicbase",
    "/out:caption.dll","/def:"+join(dllSource,"dwmapi.def"),"hit.obj","guest-gui.obj","kernelbase.lib");
  imports("dwmapi",["DwmDefWindowProc","DwmGetWindowAttribute","DwmSetWindowAttribute"]);
  imports("user32","RegisterClassW CreateWindowExW DestroyWindow BeginPaint EndPaint GetWindowRect DefWindowProcW PostQuitMessage GetMessageW DispatchMessageW".split(" "));
  imports("msvcrt",["_cputs"]);
  cc(join(import.meta.dirname,"probe.c"),"probe.obj",...(profile?["-DEXECUTE_DWM_FIXTURE_MATRIX"]:[]));
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","probe.obj","user32.lib","dwmapi.lib","msvcrt.lib");
  for(const name of ["probe.exe","caption.dll"]) copyFileSync(join(work,name),join(out,name));
} finally {
  rmSync(work,{recursive:true,force:true});
}
