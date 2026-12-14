import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

const [, ,directory]=process.argv;
if (!directory) throw Error("usage: node lib/tests/winrt/build-free-activation.mjs OUTPUT");
const out=resolve(directory);
const work=mkdtempSync(join(tmpdir(),"execute-free-activation-"));
const zig=process.env.ZIG??"zig";
const run=(...args)=>runCommand([zig,...args],work);
try {
  mkdirSync(out,{recursive:true});
  for (const [dll,entries] of [
    ["kernel32",["ExitProcess","GetCurrentThreadId","GetModuleHandleW","GetProcAddress"]],
    ["combase",["CoInitializeEx","CoGetApartmentType","CoCreateInstance","CoUninitialize",
      "CoRegisterClassObject","CoRevokeClassObject"]],
  ]) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+entries.join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  for (const [name,defines,link] of [
    ["free-activation.exe",[],["/subsystem:console","/entry:start","/fixed"]],
    ["execute-free-server.dll",["-DFREE_SERVER"],
      ["/dll","/noentry","/dynamicbase","/export:DllGetClassObject","/export:ReadFreeActivation"]],
  ]) {
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-stack-protector","-Werror",
      ...defines,"-c",join(import.meta.dirname,"free-activation.c"),"-o","fixture.obj");
    run("lld-link","/machine:x64","/nodefaultlib",...link,"/out:"+join(out,name),
      "fixture.obj","kernel32.lib","combase.lib");
  }
} finally {
  rmSync(work,{recursive:true,force:true});
}
