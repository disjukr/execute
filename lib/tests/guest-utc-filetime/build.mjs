import {mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";

const output=resolve(process.argv[2] ?? "build/guest-utc-filetime");
const work=mkdtempSync(join(tmpdir(),"execute-utc-filetime-fixture-"));
const run=(...args)=>runCommand([process.env.ZIG ?? "zig",...args],work);
try {
  mkdirSync(output,{recursive:true});
  const baseImports={
    ntdll:["NtQuerySystemTime","ZwQuerySystemTime","NtAllocateVirtualMemory","NtProtectVirtualMemory","NtFreeVirtualMemory"],
    kernel32:["GetModuleHandleW","GetProcAddress","GetCommandLineW","ExitProcess"],
    msvcrt:["_cputs"],
  };
  const time=["GetSystemTimeAsFileTime","GetSystemTime"];
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
      "-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  for (const apiset of [false,true]) {
    const imports=apiset ? {...baseImports,"api-ms-win-core-sysinfo-l1-1-0":time}
      : {...baseImports,kernel32:[...baseImports.kernel32,...time]};
    for (const [dll,names] of Object.entries(imports)) {
      writeFileSync(join(work,dll+".def"),`LIBRARY ${dll}.dll\nEXPORTS\n${names.join("\n")}\n`);
      run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
    }
    const name="guest-utc-filetime"+(apiset?"-apiset":"")+".exe";
    run("lld-link","/machine:x64","/entry:start","/subsystem:console","/fixed","/nodefaultlib",
        "/out:"+join(output,name),"probe.obj",...Object.keys(imports).map(dll=>dll+".lib"));
  }
} finally {rmSync(work,{recursive:true,force:true});}
