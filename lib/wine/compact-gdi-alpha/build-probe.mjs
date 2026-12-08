import assert from "node:assert/strict";
import {copyFileSync,mkdirSync,mkdtempSync,rmSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {tmpdir} from "node:os";
import {runCommand} from "../../build-tools.js";

const output=process.argv[2];
assert(output,"usage: node lib/wine/compact-gdi-alpha/build-probe.mjs OUTPUT");
const result=resolve(output),work=mkdtempSync(join(tmpdir(),"execute-gdi-alpha-probe-"));
const zig=process.env.ZIG??"zig";
const run=(...args)=>runCommand([zig,...args],work);
try {
  for (const [dll,names] of Object.entries({
    kernel32:"ExitProcess",
    user32:"RegisterClassW CreateWindowExW BeginPaint EndPaint DefWindowProcW DestroyWindow PostQuitMessage GetMessageW DispatchMessageW",
    gdi32:"GdiAlphaBlend CreateSolidBrush SelectObject PatBlt DeleteObject GetPixel CreateCompatibleDC CreateDIBSection CreateRectRgn CombineRgn SelectClipRgn SetViewportOrgEx CreateCompatibleBitmap DeleteDC",
    msvcrt:"_cputs",
  })) {
    writeFileSync(join(work,dll+".def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+names.replaceAll(" ","\n")+"\n");
    run("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror",
    "-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:windows","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj","kernel32.lib","user32.lib","gdi32.lib","msvcrt.lib");
  mkdirSync(result,{recursive:true});
  copyFileSync(join(work,"probe.exe"),join(result,"probe.exe"));
} finally {
  rmSync(work,{recursive:true,force:true});
}
