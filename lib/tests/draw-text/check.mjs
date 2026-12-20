import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInNewContext, runInThisContext } from "node:vm";

const [runtime,fixture,mode]=process.argv.slice(2);
assert.ok(runtime && fixture && (mode===undefined || mode==="--expect-missing-export" || mode==="--single-line"),
  "usage: node lib/tests/draw-text/check.mjs RUNTIME_BUILD DRAW_TEXT_BUILD [--expect-missing-export|--single-line]");
const read=name=>readFileSync(join(runtime,"assets",name));
const ops=read("process-services.js");
const terminate=runInNewContext(ops.toString()+"\nRPC_PROCESS_TERMINATE");
const run=runInThisContext([ops,read("pe.js"),read("api-set-schema.js"),read("run.js"),"runExecutable"].join("\n"));
const module=new WebAssembly.Module(read("process.wasm"));
const image=readFileSync(join(fixture,"draw-text.exe"));
const font=readFileSync(join(fixture,"execute-metrics.ttf"));
const libraries=Object.fromEntries(["kernelbase.dll","user32.dll","gdi32.dll"].map(name=>[name,read(name)]));
const handle=0x40000001;
let opens=0,closes=0;
const test=()=>run(module,image,()=>{},{imagePath:"C:\\Fixture\\draw-text.exe",libraries,hostFiles:true,
  commandLine:mode==="--single-line" ? "S" : undefined,
  request(q) {
    switch(q.op) {
      case "libraryOpen": return {status:2};
      case "fileOpen":
        assert.equal(q.path,"C:\\Fixture\\ExecuteMetrics.ttf");
        assert.equal(q.access,0x80100080); // GENERIC_READ | SYNCHRONIZE | FILE_READ_ATTRIBUTES
        assert.equal(q.mode,3);
        assert.equal(opens++,0);
        return {status:0,values:[handle,font.length]};
      case "fileBeginRead":
        assert.equal(q.handle,handle);
        return {status:0,values:[0,Math.min(font.length,q.count)]};
      case "fileRead":
        assert.equal(q.handle,handle);
        assert.ok(q.offset>=0 && q.count>=0 && q.offset+q.count<=font.length);
        new Uint8Array(q.buffer).set(font.subarray(q.offset,q.offset+q.count));
        return {status:0,values:[q.count]};
      case "fileClose":
        assert.equal(q.handle,handle);
        assert.equal(closes++,0);
        return {status:0};
      case terminate: return {status:0,values:[q.timeout]};
      default: assert.fail("Unexpected guest provider operation: "+q.op);
    }
  },
});
if (mode==="--expect-missing-export") {
  assert.throws(test,/(?:Missing export.*DrawTextExW.*user32\.dll|DrawTextExW.*Missing export.*user32\.dll)/i);
  assert.deepEqual([opens,closes],[0,0],"An eager missing USER32 import must precede the guest entrypoint");
  console.log("Known red: USER32 DrawTextExW is absent; no fixture code or font provisioning ran");
} else {
  assert.equal(test(),42,"DrawTextExW must pass actual Win32 layout and DIB clipping");
  assert.deepEqual([opens,closes],[1,1]);
  console.log("AMD64 DrawTextExW measured real selected text and clipped real guest DIB ink");
}
