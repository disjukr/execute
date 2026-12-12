import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join,resolve} from "node:path";
import {runCommand} from "../../build-tools.js";
import {buildBuiltins} from "../../process/builtins-pe.js";

const zig=process.env.ZIG||"zig", out=resolve(process.argv[2]||"build/kernelbase-load-library-ex");
const work=mkdtempSync(join(tmpdir(),"execute-load-library-ex-"));
const run=(...args)=>runCommand([zig,...args],work);
for(const dir of ["app","sys","altered"]) mkdirSync(join(out,dir),{recursive:true});
try {
  buildBuiltins(zig,join(import.meta.dirname,"../../../vendor/wine"),work);
  function image(dir,name,value,leaf,dep,resource){
    const obj=dir+"-"+name+".obj";
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-Werror",
      "-DIMAGE_VALUE="+value,...(leaf?["-DLEAF"]:[]),"-c",join(import.meta.dirname,"image.c"),"-o",obj);
    run("lld-link","/machine:x64","/subsystem:console","/dll","/dynamicbase","/entry:Entry","/nodefaultlib",
      "/out:"+join(out,dir,name+".dll"),"/implib:"+dir+"-"+name+".lib",
      "/export:"+(leaf?"HelperValue":"Observe"),obj,...(dep?[dep]:[]),...(resource?[resource]:[]));
  }
  image("app","support",10,true);
  image("sys","support",20,true);
  image("app","useronly",50,true);
  image("app","variant",100,false,"app-support.lib");
  image("sys","variant",200,false,"sys-support.lib");
  image("sys","broken",900,false,"app-useronly.lib");
  image("app","altered-support",70,true);
  image("altered","altered-support",90,true);
  image("altered","altered",400,false,"altered-altered-support.lib");
  run("rc","/fo","datafile.res",join(import.meta.dirname,"datafile.rc"));
  image("app","datafile",300,false,"app-support.lib","datafile.res");

  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-Werror",
    "-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  for(const [name,dll] of [["direct","kernelbase.dll"],["api-set","api-ms-win-core-libraryloader-l1-1-0.dll"]]){
    writeFileSync(join(work,name+".def"),"LIBRARY "+dll+"\nEXPORTS\nLoadLibraryExW\n");
    run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
    run("lld-link","/machine:x64","/subsystem:console","/entry:Start","/fixed","/nodefaultlib",
       "/out:"+join(out,name+".exe"),"probe.obj",name+".lib","kernel32.lib","ntdll.lib");
  }
} finally {
  rmSync(work,{recursive:true,force:true});
}
