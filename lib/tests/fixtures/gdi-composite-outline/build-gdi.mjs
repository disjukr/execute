import assert from "node:assert/strict";
import {execFileSync} from "node:child_process";
import {mkdirSync,writeFileSync} from "node:fs";
import {join,resolve} from "node:path";
import {buildBuiltins,builtinExports,services} from "../../../process/builtins-pe.js";
import {buildGui} from "../../../wine/dlls/build.js";

const [dest,wineArg]=process.argv.slice(2);
assert(dest,"usage: node build-gdi.mjs OUTPUT [PINNED_WINE]");
const work=resolve(dest);
const wine=resolve(wineArg ?? join(import.meta.dirname,"../../../../vendor/wine"));
const zig=process.env.ZIG ?? "zig";
mkdirSync(work,{recursive:true});
buildBuiltins(zig,wine,work);
for (const dll of Object.keys(services)) {
  writeFileSync(join(work,"imports.def"),"LIBRARY "+dll+".dll\nEXPORTS\n"+
    builtinExports(dll).join("\n")+"\n");
  execFileSync(zig,["dlltool","-m","i386:x86-64","-d","imports.def","-l",dll+".lib"],{cwd:work});
}
// Reuse the ordinary build inputs, fragments, imports and definition, but
// compile one extra standalone GDI image only for this test. No runtime,
// package manifest, broker or general-purpose selector enables the flag.
const shim=join(work,"zig-collect-gdi.cjs");
writeFileSync(shim,`#!${process.execPath}
const cp=require("node:child_process");
const a=process.argv.slice(2),zig=${JSON.stringify(zig)};
cp.execFileSync(zig,a,{stdio:"inherit"});
if (a[0]==="cc" && a.includes("gdi32.obj"))
  cp.execFileSync(zig,[...a.slice(0,-1),"gdi32-translated.obj",
    "-DEXECUTE_TEST_GDI_TRANSLATED_COMPOSITES"],{stdio:"inherit"});
if (a[0]==="lld-link" && a.includes("/out:gdi32.dll")) {
  const replacements={"/out:gdi32.dll":"/out:gdi32-translated.dll",
    "/implib:gdi32.lib":"/implib:gdi32-translated.lib","gdi32.obj":"gdi32-translated.obj"};
  cp.execFileSync(zig,a.map(x=>replacements[x] ?? x),{stdio:"inherit"});
}
`,{mode:0o700});
buildGui(shim,wine,work,work);
