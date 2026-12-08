import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { runInThisContext } from "node:vm";
import { fixturePickerDispatch } from "./wire-fixture.mjs";

const [, ,runtime,capsule]=process.argv;
assert.ok(runtime && capsule,"usage: node lib/tests/file-dialog/check-events.mjs RUNTIME_BUILD CAPSULE_BUILD");
const read=name=>readFileSync(join(runtime,"assets",name));
const load=name=>readFileSync(join(capsule,name));
const marker="    guiRequest(hwnd,op,arg,reply) {";
const source=read("run.js").toString();
assert.ok(source.includes(marker));
const dispatch=fixturePickerDispatch("", "const answer=options.testPicker(requested);");
const run=runInThisContext([
  read("process-services.js"),read("pe.js"),read("api-set-schema.js"),
  source.replace(marker,()=>marker+dispatch),"runExecutable",
].join("\n"));
const module=new WebAssembly.Module(read("process.wasm"));
const parent="C:\\Workspace\\Projects";
const first=parent+"\\Blocked.txt", second=parent+"\\日本어.txt";
const choices=[{path:first,flags:0},{path:second,flags:0},{status:0x800704c7},{path:first,flags:0}];
const stats=[];
const code=run(module,load("file-dialog-events.exe"),()=>{},{
  libraries:{"kernelbase.dll":read("kernelbase.dll"),"shell32.dll":read("shell32.dll"),
    "comdlg32.dll":load("comdlg32.dll")},
  testPicker(request) {
    const retry=choices.length===3;
    assert.ok(choices.length);
    assert.equal(request.mode,"open");
    assert.equal(request.folder,retry ? parent : undefined);
    assert.equal(request.filename,retry ? "Blocked.txt" : undefined);
    return choices.shift();
  },
  request(r) {
    if (r.op==="libraryOpen") return {status:2};
    if (r.op===7) return {status:0,values:[r.timeout]};
    assert.equal(r.op,"guestStat");
    stats.push(r.path);
    return {status:r.path===parent ? 0 : [first,second].includes(r.path) ? 1 : 0x80070002};
  },
});
assert.equal(code,42);
assert.equal(choices.length,0);
assert.deepEqual(stats,[first,second,first]);
console.log("AMD64 OnFileOk sees the candidate, can veto/reselect and Close, with reentrant event subscription lifetime");
