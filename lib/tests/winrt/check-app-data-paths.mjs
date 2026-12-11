import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";

const [, ,runtime,capsule]=process.argv;
assert.ok(runtime && capsule,"usage: node lib/tests/winrt/check-app-data-paths.mjs RUNTIME_BUILD WINRT_BUILD");
const assets=name=>readFileSync(join(runtime,"assets",name));
const work=mkdtempSync(join(tmpdir(),"execute-app-data-paths-"));
const run=(...args)=>runCommand([process.env.ZIG || "zig",...args],work);
function imports(name,names) {
  const def=name+".def";
  writeFileSync(join(work,def),`LIBRARY ${name}.dll\nEXPORTS\n${names.join("\n")}\n`);
  run("dlltool","-m","i386:x86-64","-d",def,"-l",name+".lib");
}
try {
  imports("kernel32",["ExitProcess","GetCommandLineW"]);
  imports("combase",["RoInitialize","RoUninitialize","RoGetActivationFactory","WindowsCreateString",
    "WindowsDeleteString","WindowsGetStringRawBuffer"]);
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-c",join(import.meta.dirname,"app-data-paths.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/fixed","/entry:start","/nodefaultlib",
    "/out:probe.exe","probe.obj","combase.lib","kernel32.lib");

  const execute=runInThisContext(["process-services.js","threads.js","pe.js","api-set-schema.js","run.js"]
    .map(assets).concat("runExecutable").join("\n"));
  const module=new WebAssembly.Module(assets("process.wasm"));
  const app=readFileSync(join(work,"probe.exe"));
  const imagePath="C:\\WinRtFixture\\probe.exe";
  const packageData={executablePath:imagePath,localFolder:"D:\\Sandbox\\LocalState",
    roamingFolder:"D:\\Sandbox\\RoamingState"};
  for (const identity of [packageData,undefined,{...packageData,executablePath:"C:\\other.exe"}]) {
    assert.equal(execute(module,app,()=>{},{
      imagePath,packageData:identity,commandLine:identity===packageData ? "Packaged" : "Unpackaged",
      libraries:{"kernelbase.dll":assets("kernelbase.dll"),"combase.dll":readFileSync(join(capsule,"combase.dll"))},
      request(q) {
        if (q.op==="libraryOpen") return {status:2};
        if (q.op===7) return {status:0,values:[q.timeout]};
        throw Error("Unexpected request "+q.op);
      },
    }),42);
  }
  console.log("AppDataPaths activation and package-scoped local and roaming paths passed");
} finally {
  rmSync(work,{recursive:true,force:true});
}
