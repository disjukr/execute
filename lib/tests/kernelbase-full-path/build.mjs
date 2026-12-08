import {mkdirSync,mkdtempSync,rmSync,writeFileSync,copyFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";
import {buildBuiltins} from "../../process/builtins-pe.js";
import {buildGui} from "../../wine/dlls/build.js";
const [dest,source,flag]=process.argv.slice(2);
if(!dest||!source||(flag&&flag!=="--build-assets"))
  throw Error("usage: build.mjs OUTPUT PINNED_WINE_SOURCE [--build-assets]");
const out=resolve(dest),wine=resolve(source),work=mkdtempSync(join(tmpdir(),"execute-kernelbase-path-"));
const zig=process.env.ZIG??"zig",run=(...args)=>runCommand([zig,...args],work);
function imports(dll,names){
  writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
  run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
}
try{
  mkdirSync(out,{recursive:true});
  if(flag){
    // Build ordinary PE assets without rebuilding any Wasm. Test only the
    // four KernelBase outputs against the exact same public runtime.
    const generated=join(work,"generated"); mkdirSync(generated);
    buildBuiltins(zig,wine,work); buildGui(zig,wine,work,generated);
    for(const suffix of ["","-936","-949","-950"]){
      const name="kernelbase"+suffix+".dll";
      copyFileSync(join(generated,name),join(out,name));
    }
  }
  imports("kernel32","GetLastError SetLastError GetCommandLineW GetProcessHeap HeapAlloc HeapFree GetEnvironmentVariableW GetModuleHandleW GetProcAddress ExitProcess".split(" "));
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  for(const [tag,dll] of [["direct","kernelbase"],["api-set","api-ms-win-core-file-l1-1-0"]]){
    imports(dll,["GetFullPathNameW"]);
    run("lld-link","/machine:x64","/subsystem:console","/nodefaultlib","/timestamp:0","/entry:start",
      "/fixed","/out:"+join(out,tag+".exe"),"probe.obj",dll+".lib","kernel32.lib");
  }
}finally{rmSync(work,{recursive:true,force:true});}
