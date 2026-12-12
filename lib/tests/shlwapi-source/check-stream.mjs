/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";

const [runtime, providers = join(runtime ?? "", "assets"), extra] = process.argv.slice(2);
if (!runtime || extra) throw Error("Usage: check-stream.mjs RUNTIME [PROVIDER_DIR]");
const work = mkdtempSync(join(tmpdir(), "execute-shcore-stream-"));
const run = (...args) => runCommand([process.env.ZIG ?? "zig", ...args], work);
const asset = name => readFileSync(join(runtime, "assets", name));
const provider = name => readFileSync(join(providers, name));

function importLibrary(name, declaration) {
  writeFileSync(join(work, "imports.def"), "LIBRARY " + name + ".dll\nEXPORTS\n" + declaration + "\n");
  run("dlltool", "-m", "i386:x86-64", "-d", "imports.def", "-l", name + ".lib");
}

try {
  importLibrary("kernel32", "ExitProcess");
  importLibrary("shcore", ["SHCreateMemStream","GetFeatureEnabledState","RecordFeatureUsage",
    "SubscribeFeatureStateChangeNotification","UnsubscribeFeatureStateChangeNotification",
    "SHCreateMemoryStreamOnSharedBuffer @270 NONAME","ReadSetting @122 NONAME","ReadBool @123 NONAME",
    "ReadExactly @19 NONAME","IStream_Reset","IStream_Size","IUnknown_Set","IUnknown_AtomicRelease",
    "SHGetValueW"].join("\n"));
  importLibrary("shlwapi", "ShlwapiCreateMemStream @12 NONAME\nSHCreateStreamOnFileEx");
  run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding", "-fno-builtin",
    "-fno-stack-protector", "-Werror", "-c", join(import.meta.dirname, "stream.c"), "-o", "stream.obj");
  run("lld-link", "/machine:x64", "/entry:start", "/subsystem:console", "/nodefaultlib",
    "/out:stream.exe", "stream.obj", "kernel32.lib", "shcore.lib", "shlwapi.lib");

  const scripts = ["process-services.js", "threads.js", "pe.js", "api-set-schema.js", "run.js"];
  const execute = runInThisContext(scripts.map(asset).concat("runExecutable").join("\n"));
  const processModule = new WebAssembly.Module(asset("process.wasm"));
  const executable = readFileSync(join(work, "stream.exe"));
  const libraries = {
    "kernelbase.dll": asset("kernelbase.dll"),
    "version.dll": asset("version.dll"),
    "user32.dll": asset("user32.dll"),
    "gdi32.dll": asset("gdi32.dll"),
    "ucrtbase.dll": asset("ucrtbase.dll"),
    "combase.dll": asset("combase.dll"),
    "shcore.dll": provider("shcore.dll"),
    "shlwapi.dll": provider("shlwapi.dll"),
  };
  let position = 0, closed = false;
  const bytes = Uint8Array.of(10,20,30,40);
  function request(q) {
    switch (q.op) {
      case 7: return {status:0,values:[q.timeout]};
      case "libraryOpen": return {status:2};
      case "registryOpen":
        assert.equal(q.path,"Software\\ExecuteStream");
        return {status:0,values:[q.handle===0x80000001 ? 41 : 42]};
      case "registryQuery": {
        if (q.name==="missing" || (q.name==="machine" && q.handle===41)) return {status:2};
        const text=q.name==="string";
        const data=text ? Buffer.from("TrUe\0","utf16le") : Uint8Array.of(q.handle===42 ? 1 : 0,0,0,0);
        if (q.buffer && q.capacity>=data.length) new Uint8Array(q.buffer).set(data);
        return {status:q.buffer && q.capacity<data.length ? 234 : 0,values:[text ? 1 : 4,data.length]};
      }
      case "registryClose": return {status:0};
      case "fileOpen":
        assert.match(q.path,/sample\.bin$/);
        return {status:0,values:[0x40000001,bytes.length]};
      case "fileGetSize": return {status:0,values:[bytes.length,0]};
      case "fileGetPosition": return {status:0,values:[position,0]};
      case "fileSetPosition":
        position=q.length;
        return {status:0};
      case "fileBeginRead": {
        const start=position;
        position=Math.min(bytes.length,start+q.count);
        return {status:0,values:[start,position-start]};
      }
      case "fileRead":
        new Uint8Array(q.buffer).set(bytes.subarray(q.offset,q.offset+q.count));
        return {status:0,values:[q.count]};
      case "fileClose":
        closed=true;
        return {status:0};
      default: throw Error("Unexpected stream request "+q.op);
    }
  }
  assert.equal(execute(processModule, executable, () => {}, { libraries,hostFiles:true,registryProvider:true,request }), 42);
  assert.ok(closed);
  console.log("Guest Shcore memory streams passed named and ordinal imports, shared backing, cloning, and release.");
} finally {
  rmSync(work, { recursive: true, force: true });
}
