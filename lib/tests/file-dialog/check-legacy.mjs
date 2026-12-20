// Actual AMD64 common dialog ABI, with the test-only picker gate explicitly provided.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
import {replyToPicker} from "./wire-fixture.mjs";

const [runtime,capsule]=process.argv.slice(2);
assert.ok(runtime && capsule,"usage: node lib/tests/file-dialog/check-legacy.mjs RUNTIME_BUILD CAPSULE_BUILD");
const read=name=>readFileSync(join(runtime,"assets",name));
const execute=runInThisContext([read("process-services.js"),read("pe.js"),read("api-set-schema.js"),
  read("run.js"),"runExecutable"].join("\n"));
const module=new WebAssembly.Module(read("process.wasm"));
const image=readFileSync(join(capsule,"legacy-file-dialog.exe"));
const dll=readFileSync(join(capsule,"comdlg32.dll"));
assert.throws(()=>execute(module,image,()=>{}),/dependency comdlg32\.dll/i);
const root="C:\\Workspace", chosen=root+"\\日本.txt", saved=root+"\\Notes.md";
const multiple=root+"\0Existing.txt\0日本.txt\0";
const fresh=root+"\\新しい.md";
const choices=[{status:0x800704c7},{path:chosen,flags:0},{path:chosen,flags:0},
  {path:saved,flags:2},{path:saved,flags:3},{path:chosen+"\0"},{path:multiple},
  {path:root+"\0Existing.txt\0..\\escape.txt\0"},{path:multiple},
  {path:fresh,flags:0},{path:fresh,flags:2}];
let picked=0;
function pick(request) {
  assert.equal(request.owner,0);
  const copy=picked>=9, multi=picked>=5 && !copy, save=picked>=3 && !multi;
  assert.equal(request.mode,save?"save":"open");
  assert.equal(!!(request.options&0x200),multi);
  assert.equal(request.folder,root);
  assert.equal(request.title,copy?"Save a guest copy":multi?"Open several guest files":
    save?"Save legacy guest file":"Open legacy guest file");
  assert.equal(request.filterIndex,save?2:1);
  assert.deepEqual(request.filters,[{name:"Text",pattern:"*.txt"},{name:"Notes",pattern:"*.md"}]);
  assert.equal(request.defaultExtension,copy?"md":save?"txt":undefined);
  if (copy) {
    assert.equal(request.filename,"新しい");
    assert.equal(request.options&0x18000,0x8000); // Require a writable result.
  }
  if (picked===2) assert.equal(request.filename,"x");
  const answer=choices[picked++];
  assert.ok(answer);
  return answer;
}
const code=execute(module,image,()=>{},{
  libraries:{"comdlg32.dll":dll,"kernelbase.dll":read("kernelbase.dll")},
  request(q) {
    if (q.op==="fileDialogPick") return replyToPicker(q,pick);
    if (q.op==="libraryOpen") return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    assert.equal(q.op,"guestStat");
    if (q.path===root) return {status:0};
    if (q.path===fresh) return {status:0x80070002};
    if (q.path===chosen || q.path===saved || q.path===root+"\\Existing.txt") return {status:1};
    throw Error("Unexpected scope: "+q.path);
  },
});
assert.equal(code,42);
assert.equal(picked,choices.length);
console.log("AMD64 COMDLG32 legacy Open/Save, title, error, buffers and overwrite validation passed");
