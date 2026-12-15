import {mkdtempSync,mkdirSync,rmSync,writeFileSync,copyFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../../build-tools.js";

if (process.argv.length!==3) throw Error("Usage: node build.mjs OUTPUT_DIR");
const out=resolve(process.argv[2]);
const work=mkdtempSync(join(tmpdir(),"execute-d2d-device-"));
const run=(...args)=>runCommand([process.env.ZIG ?? "zig",...args],work);
try {
  const imports={kernel32:["ExitProcess","LoadLibraryW","GetProcAddress","VirtualQuery","VirtualProtect"],msvcrt:["_cputs"],
    gdi32:["CreateCompatibleDC","CreateDIBSection","SelectObject","GetPixel","DeleteObject","DeleteDC"]};
  for (const [dll,names] of Object.entries(imports)) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.join("\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  run("c++","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-fno-exceptions","-fno-rtti","-Werror","-c",join(import.meta.dirname,"probe.cpp"),"-o","probe.obj");
  mkdirSync(out,{recursive:true});
  for (const [exe,entry] of [["d2d-device.exe","start"],["d2d-geometry.exe","start_geometry"],["d2d-lines.exe","start_lines"]]) {
    run("lld-link","/machine:x64","/subsystem:console","/entry:"+entry,"/fixed","/nodefaultlib",
      "/out:"+exe,"probe.obj","kernel32.lib","msvcrt.lib","gdi32.lib");
    copyFileSync(join(work,exe),join(out,exe));
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-c",join(import.meta.dirname,"warp-kmt.c"),"-o","warp-kmt.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start_warp_kmt","/nodefaultlib",
    "/out:warp-kmt.exe","warp-kmt.obj","kernel32.lib");
  copyFileSync(join(work,"warp-kmt.exe"),join(out,"warp-kmt.exe"));
} finally {
  rmSync(work,{recursive:true,force:true});
}
