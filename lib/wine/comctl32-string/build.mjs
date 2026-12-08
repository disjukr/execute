import assert from "node:assert/strict";
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";
assert(process.argv[2],"usage: node lib/wine/comctl32-string/build.mjs ARTIFACT");
const result=resolve(process.argv[2]),work=mkdtempSync(join(tmpdir(),"execute-comctl-string-"));
const zig=process.env.ZIG ?? "zig",here=import.meta.dirname;
const run=(...args)=>runCommand([zig,...args],work);
const compile=(source,out,...defines)=>run("cc","-target","x86_64-windows-gnu","-O2",
  "-ffreestanding","-fno-builtin","-Werror",...defines,"-c",join(here,source),"-o",out);
try {
  writeFileSync(join(work,"kernel32.def"),"LIBRARY kernel32.dll\nEXPORTS\n"
    +"ExitProcess\nGetCommandLineW\nGetProcessHeap\nHeapValidate\nLocalAlloc\nLocalFree\n");
  run("dlltool","-m","i386:x86-64","-d","kernel32.def","-l","kernel32.lib");
  compile("str_set_ptr.c","str_set_ptr.obj");
  compile("str_set_ptr.c","str_set_ptr_oom.obj","-DEXECUTE_STR_SET_PTR_TEST_FAIL_ALLOCATION");
  compile("probe.c","probe.obj");
  for (const [name,object] of [["comctl32","str_set_ptr"],["comctl32-oom","str_set_ptr_oom"]])
    run("lld-link","/machine:x64","/dll","/noentry","/nodefaultlib","/dynamicbase",
      "/out:"+name+".dll","/implib:"+name+".lib","/def:"+join(here,"str_set_ptr.def"),
      object+".obj","kernel32.lib");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj","kernel32.lib","comctl32.lib");
  mkdirSync(result,{recursive:true});
  for (const name of ["comctl32.dll","comctl32-oom.dll","probe.exe","str_set_ptr.obj"])
    copyFileSync(join(work,name),join(result,name));
} finally {
  rmSync(work,{recursive:true,force:true});
}
