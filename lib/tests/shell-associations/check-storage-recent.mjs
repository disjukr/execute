import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
import {assertAugmentation,assertStorageRecentAugmentation} from "./pe-contract.mjs";
import {storageRecentStore} from "../../wine/shell-associations/storage-recent-store.mjs";

const [runtime,association,capsule,mode,...extra]=process.argv.slice(2);
assert.ok((!mode || mode==="--image-lists") && !extra.length);
assert.ok(runtime&&association&&capsule,
  "usage: node lib/tests/shell-associations/check-storage-recent.mjs RUNTIME SHELL_ASSOCIATIONS STORAGE_RECENT_CAPSULE [--image-lists]");
const read=name=>readFileSync(join(runtime,"assets",name));
const ordinary=read("shell32.dll"), prior=readFileSync(join(association,"shell32.dll"));
const augmented=readFileSync(join(capsule,"shell32.dll"));
assertAugmentation(ordinary,prior);
assertStorageRecentAugmentation(prior,augmented,{imageLists:mode==="--image-lists"});
const execute=runInThisContext([
  "process-services.js","pe.js","api-set-schema.js","run.js",
].map(read).concat("runExecutable").join("\n"));
const wasm=new WebAssembly.Module(read("process.wasm"));
const fixture=readFileSync(join(capsule,"storage-recent.exe"));
for (const shell of [ordinary,prior])
  assert.throws(()=>execute(wasm,fixture,()=>{}, {libraries:{"shell32.dll":shell,"kernelbase.dll":read("kernelbase.dll")}}),
    /Missing export #903 in SHELL32\.dll/i);

const visits=[],posts=[];
const first="C:\\Books\\日本.TXT", lower="c:\\books\\日本.txt";
const missing="C:\\Books\\Missing.txt", denied="C:\\Books\\Denied.txt";
const folder="C:\\Books\\Folder.txt", exe="C:\\Books\\Skip.exe";
assert.equal(execute(wasm,fixture,()=>{}, {
  libraries:{"shell32.dll":augmented,"kernelbase.dll":read("kernelbase.dll")},
  commandLine:"storage-recent.exe 0",
  request(query) {
    if (query.op==="libraryOpen") return {status:2};
    if (query.op===7) return {status:0,values:[query.timeout]};
    if (query.op==="guestStat") {
      visits.push(query.path);
      return {status:query.path===missing ? 0x80070002 : query.path===denied ? 0x80070005 : query.path===folder ? 0 : 1};
    }
    assert.equal(query.op,"shellStorageRecent","No ordinary MRU or other access");
    posts.push({path:query.path,mode:query.mode});
    return {status:query.path===missing || query.path===denied ? 0x80070002 : 0};
  },
}),42);
assert.deepEqual(visits,[first,missing,denied,folder,exe]);
assert.deepEqual(posts,[
  {path:first,mode:2},{path:first,mode:3},{path:lower,mode:2},{path:missing,mode:2},{path:denied,mode:2},
]);
const allowed=new AbortController(), store=storageRecentStore(allowed.signal);
const other=storageRecentStore(new AbortController().signal);
const sample={path:first,mode:2};
assert.ok(store.receive(sample)); sample.path=missing;
assert.ok(store.receive({path:lower,mode:2}));
assert.ok(store.receive({path:first,mode:3}));
const expected=store.read();
assert.deepEqual(expected,[{path:first,mode:3},{path:lower,mode:2}]);
assert.ok(Object.isFrozen(expected)&&expected.every(Object.isFrozen));
assert.deepEqual(other.read(),[]);
for (const path of [exe,"\\\\Host\\Share\\intro.txt","relative.txt","C:\\Books\\..\\intro.txt",
  "C:\\Books\\NUL.txt","C:\\Books\\intro.txt:stream","C:\\\\intro.txt"])
  assert.equal(store.receive({path,mode:2}),false);
assert.equal(store.receive({path:first,mode:4}),false);
assert.equal(store.receive(null),false);
allowed.abort();
assert.equal(store.receive({path:missing,mode:2}),false);
assert.equal(store.read(),expected);
console.log("Node: diagnostic-only #903 enforces the eight-argument native shape; immutable local history keeps opaque modes separate");
