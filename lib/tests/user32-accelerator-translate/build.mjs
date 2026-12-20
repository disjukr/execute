import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";

const zig=process.env.ZIG ?? "zig";
const output=resolve(process.argv[2] ?? "build/user32-accelerator-translate");
const work=mkdtempSync(join(tmpdir(),"execute-user32-accelerator-pe-"));
const run=(...cmd)=>runCommand([zig,...cmd],work);
try {
  mkdirSync(output,{recursive:true});
  const imports={
    user32:["CreateAcceleratorTableW","DestroyAcceleratorTable","TranslateAcceleratorW","GetSystemMenu","CreatePopupMenu","AppendMenuW","EnableMenuItem",
            "RegisterClassW","CreateWindowExW","DestroyWindow","GetMessageW","GetKeyState"],
    msvcrt:["_cputs"],
    kernel32:["GetCommandLineW","GetModuleHandleW","ExitProcess","CreateThread","CreateProcessW",
              "GetExitCodeThread","GetExitCodeProcess","WaitForSingleObject","CloseHandle"],
  };
  for (const [dll,names] of Object.entries(imports)) {
    writeFileSync(join(work,dll+".def"),`LIBRARY ${dll}.dll\nEXPORTS\n${names.join("\n")}\n`);
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(import.meta.dirname,"fixture.c"),"-o","fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
      "/out:"+join(output,"user32-accelerator-translate.exe"),"fixture.obj",
      ...Object.keys(imports).map(name=>name+".lib"));
} finally {rmSync(work,{recursive:true,force:true});}
