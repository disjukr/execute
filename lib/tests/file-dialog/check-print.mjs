// An actual AMD64 PE eagerly imports the four Notepad common-dialog exports.
// The browser/Wasm Wine server owns the guest HWND; no host APIs are installed.
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInNewContext,runInThisContext} from "node:vm";

const [runtime,capsule]=process.argv.slice(2);
assert.ok(runtime&&capsule,"usage: node lib/tests/file-dialog/check-print.mjs RUNTIME_BUILD CAPSULE_BUILD");
const read=name=>readFileSync(join(runtime,"assets",name));
const services=read("process-services.js");
const execute=runInThisContext([services,read("pe.js"),read("api-set-schema.js"),read("run.js"),"runExecutable"].join("\n"));
const module=new WebAssembly.Module(read("process.wasm"));
const image=readFileSync(join(capsule,"print-file-dialog.exe"));
const comdlg=readFileSync(join(capsule,"comdlg32.dll"));
const base=Object.fromEntries(["kernelbase.dll","user32.dll","gdi32.dll"].map(name=>[name,read(name)]));
assert.throws(()=>execute(module,image,()=>{},{libraries:base}),/dependency comdlg32\.dll/i,
  "The ordinary runtime has no COMDLG redirect");
const [relations,isWindow]=runInNewContext(services.toString()+"\n[GUI_QUERY_WINDOW_RELATION,GUI_IS_WINDOW]");
let ownerQueries=0;
function runFixture() {
  const {exports:server}=new WebAssembly.Instance(new WebAssembly.Module(read("process-server.wasm")),
    {transport:{keysChanged(){},wake(){}}});
  assert.equal(server.create(0),0);
  const values=()=>Array.from(new Uint32Array(server.memory.buffer,server.result(),4));
  const [,,,tid]=values();
  const request=q=>{
    if (q.op==="libraryOpen") return {status:2};
    if (q.op===7) return {status:0,values:[q.timeout]};
    assert.fail("Printing metadata must not touch a host provider: "+q.op);
  };
  return execute(module,image,()=>{},{libraries:{...base,"comdlg32.dll":comdlg},request,
    surface:{call(hwnd,command,arg) {
      assert.ok(command===relations || command===isWindow,"No guest dialog surface, DC, or print output can be opened");
      if (command===isWindow) ownerQueries++;
      return server.windowCommand(tid,hwnd,command,arg) ? {status:0,values:values()} : {status:1};
    }},
  });
}
assert.equal(runFixture(),42);
assert.equal(runFixture(),42,"The second guest cannot inherit a configured default");
assert.ok(ownerQueries>10,"PrintDlgExW validated actual guest HWNDs");
console.log("AMD64 opt-in COMDLG: four eager imports, true no-default HRESULT/error, verified guest HWND and caller-owned headless metadata passed");
