import assert from "node:assert/strict";
import {cpSync,copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync,readFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";
import {buildBuiltins} from "../../process/builtins-pe.js";
import {buildServer} from "../server/build.js";
import {generateWineWin32uServices} from "../win32u/services.mjs";
import {windowsPath} from "../../browser/windows-path.ts";

const [target,wineSource,baseRuntime]=process.argv.slice(2);
assert(target&&wineSource&&baseRuntime,"usage: ZIG=zig node build.mjs OUTPUT PINNED_WINE_SOURCE MATCHED_ORDINARY_RUNTIME");
const out=resolve(target),wine=resolve(wineSource),work=mkdtempSync(join(tmpdir(),"execute-cloak-reason-build-"));
const runtime=join(out,"runtime"),assets=join(runtime,"assets");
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
  cpSync(resolve(baseRuntime),runtime,{recursive:true,errorOnExist:true,force:false});
  buildServer(zig,wine,work,join(assets,"process-server.wasm"));
  const source=resolve(import.meta.dirname,"../..");
  const operations=Array.from(readFileSync(join(source,"process/process-services.h"),"utf8").matchAll(/^    ([A-Z_]+) = (\d+)/gm),
    ([,name,value])=>"const "+name+" = "+value+";");
  writeFileSync(join(assets,"process-services.js"),[...operations,...generateWineWin32uServices(wine,work)].join("\n"));
  writeFileSync(join(assets,"server-worker.js"),windowsPath.toString()+"\n"+
    readFileSync(join(source,"browser/server-worker.js"),"utf8"));
  copyFileSync(join(source,"browser/process-group.js"),join(runtime,"process-group.js"));

  buildBuiltins(zig,wine,work);
  imports("kernelbase",["RegGetValueW"]);
  const dllSource=resolve(import.meta.dirname,"../dlls");
  for(const [name,flags] of [["ordinary",[]],["owner-reason",["-DEXECUTE_TEST_DWM_OWNED_CLOAK_REASON"]]]) {
    cc(join(dllSource,"dwmapi.c"),name+".obj",...flags);
    run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/timestamp:0","/dynamicbase",
      "/out:"+name+".dll","/def:"+join(dllSource,"dwmapi.def"),name+".obj","guest-gui.obj","kernelbase.lib");
    copyFileSync(join(work,name+".dll"),join(out,name+".dll"));
  }
  imports("dwmapi",["DwmGetWindowAttribute","DwmSetWindowAttribute"]);
  imports("user32","RegisterClassW CreateWindowExW DestroyWindow BeginPaint EndPaint GetWindow SetWindowLongPtrW IsWindow IsWindowVisible DefWindowProcW GetMessageW DispatchMessageW FillRect".split(" "));
  imports("gdi32",["CreateSolidBrush","DeleteObject"]);
  imports("msvcrt",["_cputs"]);
  imports("kernel32",["GetLastError"]);
  cc(join(import.meta.dirname,"probe.c"),"probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib","/timestamp:0",
    "/out:probe.exe","probe.obj","user32.lib","dwmapi.lib","gdi32.lib","msvcrt.lib","kernel32.lib","guest-gui.obj");
  copyFileSync(join(work,"probe.exe"),join(out,"probe.exe"));
} finally {
  rmSync(work,{recursive:true,force:true});
}
