// Actual AMD64 common dialog ABI, with the test-only picker gate explicitly provided.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
import {fixturePickerDispatch} from "./wire-fixture.mjs";

const [runtime,capsule]=process.argv.slice(2);
assert.ok(runtime && capsule,"usage: node lib/tests/file-dialog/check-legacy.mjs RUNTIME_BUILD CAPSULE_BUILD");
const read=name=>readFileSync(join(runtime,"assets",name));
const marker="    guiRequest(hwnd,op,arg,reply) {";
const source=read("run.js").toString();
assert.ok(source.includes(marker));
const dispatch=fixturePickerDispatch("if (!options.testPicker) return 0x80004001;",
  "const answer=options.testPicker(requested);");
const execute=runInThisContext([read("process-services.js"),read("pe.js"),read("api-set-schema.js"),
  source.replace(marker,()=>marker+dispatch),"runExecutable"].join("\n"));
const module=new WebAssembly.Module(read("process.wasm"));
const image=readFileSync(join(capsule,"legacy-file-dialog.exe"));
const dll=readFileSync(join(capsule,"comdlg32.dll"));
assert.throws(()=>execute(module,image,()=>{}),/dependency comdlg32\.dll/i);
const root="C:\\Workspace", chosen=root+"\\日本.txt", saved=root+"\\Notes.md";
const choices=[{status:0x800704c7},{path:chosen,flags:0},{path:chosen,flags:0},
  {path:saved,flags:2},{path:saved,flags:3}];
let picked=0;
const code=execute(module,image,()=>{},{
  libraries:{"comdlg32.dll":dll,"kernelbase.dll":read("kernelbase.dll")},
  testPicker(request) {
    assert.equal(request.owner,0);
    const save=picked>=3;
    assert.equal(request.mode,save?"save":"open");
    assert.equal(request.folder,root);
    assert.equal(request.title,save?"Save legacy guest file":"Open legacy guest file");
    assert.equal(request.filterIndex,save?2:1);
    assert.deepEqual(request.filters,[{name:"Text",pattern:"*.txt"},{name:"Notes",pattern:"*.md"}]);
    assert.equal(request.defaultExtension,save?"txt":undefined);
    if (picked===2) assert.equal(request.filename,"x");
    const answer=choices[picked++];
    assert.ok(answer);
    return answer;
  },
  request(q) {
    if (q.op==="libraryOpen") return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    assert.equal(q.op,"guestStat");
    if (q.path===root) return {status:0};
    if (q.path===chosen || q.path===saved) return {status:1};
    throw Error("Unexpected scope: "+q.path);
  },
});
assert.equal(code,42);
assert.equal(picked,choices.length);
console.log("AMD64 COMDLG32 legacy Open/Save, title, error, buffers and overwrite validation passed");
