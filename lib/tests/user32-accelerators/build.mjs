import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";

const zig=process.env.ZIG ?? "zig";
const output=resolve(process.argv[2] ?? "build/user32-accelerators");
const work=mkdtempSync(join(tmpdir(),"execute-user32-accelerator-pe-"));
const run=(...cmd)=>runCommand([zig,...cmd],work);
try {
  mkdirSync(output,{recursive:true});
  const imports={
    user32:["CreateAcceleratorTableW","CopyAcceleratorTableW","DestroyAcceleratorTable","CreatePopupMenu","DestroyMenu","GetDesktopWindow"],
    kernel32:["GetCommandLineW","SetLastError","GetLastError","ExitProcess","CreateProcessW","CreateThread",
              "GetExitCodeThread","GetExitCodeProcess","WaitForSingleObject","CloseHandle"],
  };
  for (const [dll,names] of Object.entries(imports)) {
    writeFileSync(join(work,dll+".def"),`LIBRARY ${dll}.dll\nEXPORTS\n${names.join("\n")}\n`);
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(import.meta.dirname,"fixture.c"),"-o","fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(output,"user32-accelerators.exe"),"fixture.obj",
      ...Object.keys(imports).map(name=>name+".lib"));
} finally {rmSync(work,{recursive:true,force:true});}
