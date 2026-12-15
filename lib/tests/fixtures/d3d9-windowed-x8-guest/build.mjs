// Only the authored AMD64 fixture and existing private SDK shim, not Execute.
import assert from "node:assert/strict";
import {mkdir,writeFile} from "node:fs/promises";
import {join,resolve} from "node:path";
import {pathToFileURL} from "node:url";
import {runCommand} from "../../../build-tools.js";
import {buildBuiltins,builtinExports} from "../../../process/builtins-pe.js";
import {buildD3D9Fixture} from "../../../wine/d3d9/build-fixture.mjs";

export async function buildProbe(work) {
  const zig=process.env.ZIG ?? "zig";
  const repo=resolve(import.meta.dirname,"../../../..");
  const run=(...args)=>runCommand([zig,...args],work);
  buildBuiltins(zig,process.env.EXECUTE_WINE_SOURCE ?? join(repo,"vendor/wine"),work);
  await writeFile(join(work,"kernel32.def"),
    "LIBRARY kernel32.dll\nEXPORTS\n"+builtinExports("kernel32").join("\n")+"\n");
  await writeFile(join(work,"user32.def"),"LIBRARY user32.dll\nEXPORTS\n"+
    "RegisterClassW\nCreateWindowExW\nDefWindowProcW\nIsWindow\nGetClientRect\nDestroyWindow\nMonitorFromPoint\nEnumDisplaySettingsW\nGetSystemMetrics\n");
  for (const name of ["kernel32","user32"])
    run("dlltool","-m","i386:x86-64","-d",name+".def","-l",name+".lib");
  buildD3D9Fixture(zig,work);
  run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-fno-stack-protector",
    "-Werror","-c",join(import.meta.dirname,"probe.c"),"-o","probe.obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:owned-x8-guest.exe","probe.obj","kernel32.lib","user32.lib","d3d9-fixture.lib");
}

if (process.argv[1] && import.meta.url===pathToFileURL(resolve(process.argv[1])).href) {
  assert.ok(process.argv.length===3,"Usage: node build.mjs <new-output-directory>");
  const work=resolve(process.argv[2]);
  await mkdir(work);
  await buildProbe(work);
}
