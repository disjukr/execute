import { copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand, readText, indexOf } from "../../build-tools.js";

const out=resolve(process.argv[2] ?? "./build/property-system");
const zig=process.env.ZIG ?? "zig";
const work=mkdtempSync(join(tmpdir(),"execute-propsys-"));
const run=(...args)=>runCommand([zig,...args],work);
const cc=(source,output,...defines)=>run("cc","-target","x86_64-windows-gnu","-O2",
    "-ffreestanding","-fno-builtin","-fno-stack-protector",...defines,"-c",source,"-o",output);
try {
  build();
} finally { rmSync(work,{recursive:true,force:true}); }

function build() {
  mkdirSync(out,{recursive:true});
  writeFileSync(join(work,"kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\n"+
    ["ExitProcess","GetCommandLineW","GetModuleHandleW","GetProcessHeap","GetProcAddress","HeapAlloc",
      "HeapReAlloc","HeapFree","EnterCriticalSection","LeaveCriticalSection","LoadLibraryW"].join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d","kernel32.def","-l","kernel32.lib");
  const propvar=readText(resolve(import.meta.dirname,"../../../vendor/wine/dlls/propsys/propvar.c"));
  const numeric=propvar.slice(indexOf(propvar,"static HRESULT PROPVAR_ConvertNumber("),
                              indexOf(propvar,"HRESULT WINAPI PropVariantToBSTR("));
  writeFileSync(join(work,"wine-propvar.inc"),numeric
    .replaceAll("strtoll(", "propvar_strtoll(").replaceAll("wcstol(", "propvar_wcstol(")
    .replaceAll(/lstrcmp(i?)([AW])\(/g,"propvar_compare$1$2(")
    .replaceAll("LONGLONG res;", "LONGLONG res=0;"));
  cc(join(import.meta.dirname,"propsys.c"),"propsys.obj","-iquote",work);
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:propsys.dll","/implib:propsys.lib","/def:"+join(import.meta.dirname,"propsys.def"),
    "propsys.obj","kernel32.lib");
  if (process.argv.includes("--runtime-only")) {
    copyFileSync(join(work,"propsys.dll"),join(out,"propsys.dll"));
    return;
  }
  const tests=resolve(import.meta.dirname,"../../tests");
  cc(join(tests,"property-system/fixture.c"),"fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:property-list.exe","fixture.obj","propsys.lib","kernel32.lib");
  cc(join(tests,"fixtures/shell-pidls.c"),"allocator.obj","-DBUILD_TASK_ALLOCATOR");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:combase.dll","allocator.obj");
  copyFileSync(join(work,"propsys.dll"),join(out,"propsys.dll"));
  mkdirSync(join(out,"tests"),{recursive:true});
  cc(join(import.meta.dirname,"propsys.c"),"propsys-oom.obj","-iquote",work,"-DEXECUTE_PROPSYS_FIXTURE_REJECT_REALLOC");
  run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
    "/out:propsys-oom.dll","/implib:propsys-oom.lib","/def:"+join(import.meta.dirname,"propsys.def"),
    "propsys-oom.obj","kernel32.lib");
  for (const name of ["property-list.exe","combase.dll","propsys-oom.dll"])
    copyFileSync(join(work,name),join(out,"tests",name));
}
