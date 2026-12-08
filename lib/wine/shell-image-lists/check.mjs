import assert from "node:assert/strict";
import { mkdtempSync,readFileSync,rmSync,writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join,resolve } from "node:path";
import { runInThisContext } from "node:vm";
import { runCommand } from "../../build-tools.js";
import { pinnedDocumentHeader } from "./pinned-resource.mjs";
const [runtime]=process.argv.slice(2);
assert.ok(runtime,"usage: node lib/wine/shell-image-lists/check.mjs RUNTIME");
const src=import.meta.dirname, read=name=>readFileSync(join(runtime,"assets",name));
const work=mkdtempSync(join(tmpdir(),"execute-shell-icon32-"));
const run=(...args)=>runCommand([process.env.ZIG??"zig",...args],work);
try {
  writeFileSync(join(work,"wine-document-bytes.h"),pinnedDocumentHeader(resolve(src,"../../../vendor/wine")));
  for(const name of ["probe","icon32"])
    run("cc","-target","x86_64-windows-gnu","-O2","-ffreestanding","-fno-builtin","-Werror","-I",work,
      "-c",join(src,name+".c"),"-o",name+".obj");
  run("lld-link","/machine:x64","/subsystem:console","/entry:start","/fixed","/nodefaultlib",
    "/out:probe.exe","probe.obj","icon32.obj");
  const execute=runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"]
    .map(read).concat("runExecutable").join("\n"));
  const code=execute(new WebAssembly.Module(read("process.wasm")),readFileSync(join(work,"probe.exe")),()=>{});
  assert.equal(code,42,"AMD64 decoder check failed (see probe.c)");
  console.log("Node/Wasm: exact pinned premultiplied BGRA and AND rows plus untouched malformed cases");
} finally {
  rmSync(work,{recursive:true,force:true});
}
