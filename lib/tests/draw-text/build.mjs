import { copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { tmpdir } from "node:os";
import { runCommand } from "../../build-tools.js";

const zig=process.env.ZIG ?? "zig";
const here=import.meta.dirname;
const output=resolve(process.argv[2] ?? "build/draw-text");
const work=mkdtempSync(join(tmpdir(),"execute-draw-text-"));
const run=(...cmd)=>runCommand([zig,...cmd],work);
try {
  mkdirSync(output,{recursive:true});
  const imports={
    user32:["DrawTextExW","DrawTextW"],
    gdi32:[
      "AddFontMemResourceEx","RemoveFontMemResourceEx","CreateFontIndirectW","CreateCompatibleDC","DeleteDC",
      "SelectObject","DeleteObject","CreateDIBSection","GetTextMetricsW","GetTextExtentPoint32W","SetBkMode",
      "SelectClipRgn","CreateRectRgn",
    ],
    kernel32:["GetCommandLineW","SetLastError","GetLastError","GetModuleHandleW","GetProcAddress","CreateFileW","ReadFile","CloseHandle","ExitProcess"],
  };
  for (const [name,entries] of Object.entries(imports)) {
    writeFileSync(join(work,name+".def"),`LIBRARY ${name}.dll\nEXPORTS\n${entries.join("\n")}\n`);
    run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-c",join(here,"fixture.c"),"-o","fixture.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:"+join(output,"draw-text.exe"),"fixture.obj",...Object.keys(imports).map(name=>name+".lib"));
  copyFileSync(join(here,"../fixtures/execute-metrics.ttf"),join(output,"execute-metrics.ttf"));
} finally { rmSync(work,{recursive:true,force:true}); }
