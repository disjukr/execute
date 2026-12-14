import assert from "node:assert/strict";
import { readFileSync, writeFileSync, mkdtempSync, rmSync } from "node:fs";
import { join, resolve } from "node:path";
import { execFileSync } from "node:child_process";
import { tmpdir } from "node:os";
import { runInThisContext } from "node:vm";

assert(process.argv[2], "Usage: node lib/tests/icu/check.mjs RUNTIME_BUILD [ICU_DLL]");
const assets = resolve(process.argv[2], "assets");
const icu = resolve(process.argv[3] ?? join(assets, "icu.dll"));
const work = mkdtempSync(join(tmpdir(), "execute-icu-"));
try {
  const runZig = (...args) => execFileSync(process.env.ZIG ?? "zig", args, {cwd:work,stdio:"inherit"});
  for (const [dll, exports] of [
    ["icu", ["u_vformatMessage", "u_countChar32", "u_charType", "u_foldCase", "ubrk_open", "ubrk_next", "ubrk_close",
      "uregex_open", "uregex_setText", "uregex_find", "uregex_findNext", "uregex_start64", "uregex_end64", "uregex_close"]],
    ["kernel32", ["ExitProcess", "GetThreadId", "GetCurrentThread", "GetCurrentThreadId",
      "TryEnterCriticalSection", "LeaveCriticalSection", "RtlCaptureContext", "RtlRestoreContext"]],
  ]) {
    writeFileSync(join(work,dll+".def"), "LIBRARY "+dll+".dll\nEXPORTS\n"+exports.join("\n")+"\n");
    runZig("dlltool","-m","i386:x86-64","-d",dll+".def","-l",dll+".lib");
  }
  runZig("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-mno-stack-arg-probe",
    "-DU_DISABLE_RENAMING=1",...["icucommon","icui18n"].map(dir=>"-I"+resolve(import.meta.dirname,"../../../vendor/wine/libs",dir)),
    "-c",join(import.meta.dirname,"fixture.c"),"-o","probe.obj");
  runZig("lld-link","/machine:x64","/entry:start","/subsystem:console","/nodefaultlib","/out:probe.exe",
    "probe.obj","icu.lib","kernel32.lib");
  const read = name => readFileSync(join(assets,name));
  const execute = runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"]
    .map(read).join("\n")+"\nrunExecutable");
  const core = new WebAssembly.Module(read("process.wasm"));
  const libraries = {"icu.dll":readFileSync(icu),"kernelbase.dll":read("kernelbase.dll"),"ucrtbase.dll":read("ucrtbase.dll")};
  const code = execute(core,readFileSync(join(work,"probe.exe")),()=>{},
    {imagePath:"C:\\icu-probe.exe",libraries});
  assert.equal(code,42,"guest ICU exit");
  console.log("PASS pinned Wine ICU plural, decimal, date, reordered UTF-16 arguments, overflow, syntax error, grapheme breaks and Unicode regex");
} finally {
  rmSync(work,{recursive:true,force:true});
}
