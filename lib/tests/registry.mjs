import assert from "node:assert/strict";
import { guestRegistry } from "../browser/registry.ts";
import { packageFolders } from "../browser/package-folders.ts";

{
  const family = "Example.App_8wekyb3d8bbwe";
  const base = "D:\\계정\\Local";
  const store = base + "\\Packages\\" + family;
  const signal = new AbortController().signal;
  const paths = [];
  const fs = { stat(path) {
    paths.push(path);
    if (path === store + "\\LocalState") return {kind:"directory"};
    if (path === store + "\\RoamingState") return {kind:"file"};
  }};
  const account = (path, type = 1) => ({
    async readValue(key, name, requested) {
      assert.equal(requested, signal);
      assert.deepEqual(key, {hive:"HKEY_CURRENT_USER", view:64,
        path:"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders"});
      assert.equal(name, "Local AppData");
      return {type, bytes:Buffer.from(path + "\0", "utf16le")};
    },
  });
  assert.deepEqual(await packageFolders(fs, family, account(base + "\\"), signal), {
    localFolder:store + "\\LocalState", roamingFolder:undefined, temporaryFolder:undefined,
  });
  assert.deepEqual(paths, ["LocalState","RoamingState","TempState"].map(name => store + "\\" + name));
  for (const root of ["D:", "relative", "\\\\host\\share", base + "\\..", base + "\0other", base + "\\NUL"])
    assert.deepEqual(await packageFolders(fs, family, account(root), signal), {});
  assert.deepEqual(await packageFolders(fs, family, account(base, 2), signal), {});
  assert.deepEqual(await packageFolders({}, family, {}, signal), {});
  await assert.rejects(packageFolders(fs, family, account(base), AbortSignal.abort()), {name:"AbortError"});
  assert.equal(paths.length, 3);
  console.log("Registered package storage uses only existing directories in the selected account");
}

const controller = new AbortController();
{
  const keys = [];
  const host = guestRegistry({
    hasKey(key) { keys.push(key.path); return true; },
    readValue() {},
  }, controller.signal);
  const open = {op:"registryOpen", handle:0x80000002, access:1};
  const parent = await host.request(9,{...open,path:"Software\\Microsoft\\.NETFramework\\Policy\\"});
  assert.equal(parent.status,0);
  assert.equal((await host.request(9,{...open,handle:parent.values[0],path:"v4.0\\"})).status,0);
  for (const path of ["\\", "\\Root", "Root\\\\Child", "Root\\..\\", "Root\\.\\"])
    assert.equal((await host.request(9,{...open,path})).status,87);
  assert.deepEqual(keys,["Software\\Microsoft\\.NETFramework\\Policy","Software\\Microsoft\\.NETFramework\\Policy\\v4.0"]);
}
{
  const calls = [];
  const provider = {
    hasKey() { return true; },
    readValue(key, name) {
      calls.push({key,name});
      return {type:1,bytes:Uint8Array.of(calls.length,0,0,0)};
    },
  };
  const old = guestRegistry(provider, controller.signal);
  const host = guestRegistry({...provider,readValueChecksKey:true},controller.signal);
  const q = {op:"registryQuery",handle:0x80000001,path:"Control Panel\\International",
    name:"sDecimal",capacity:4,buffer:new SharedArrayBuffer(4)};
  assert.equal(old.canQueryPath,false);
  assert.equal(host.canQueryPath,true);
  assert.equal((await old.request(1,q)).status,5);
  for (const path of ["\\", "\\Root", "Root\\\\Child", "Root\\..\\", "Root\\.\\", "x\0y"])
    assert.equal((await host.request(1,{...q,path})).status,87);
  const opened = await host.request(1,{op:"registryOpen",handle:q.handle,path:"Example",access:1});
  assert.equal((await host.request(1,{...q,handle:opened.values[0]})).status,5);
  assert.equal(calls.length,0);
  assert.deepEqual(await host.request(1,q),{status:0,values:[1,4]});
  assert.deepEqual(calls,[{key:{hive:"HKEY_CURRENT_USER",path:q.path,view:64},name:q.name}]);
  assert.equal(new Uint8Array(q.buffer)[0],1);
  assert.equal((await host.request(1,{...q,capacity:2})).status,234);
  assert.equal(new Uint8Array(q.buffer)[0],1);
  assert.equal((await host.request(1,q)).status,0);
  assert.equal(new Uint8Array(q.buffer)[0],3);
}
let settle;
const queried = [];
const registry = guestRegistry({
  hasKey: () => true,
  readValue(key, name, signal) {
    assert.equal(signal, controller.signal);
    queried.push({ key, name });
    if (name === "wait") return new Promise(resolve => { settle = resolve; });
    return { type: 1, bytes: Uint8Array.of(65, 0, 0, 0) };
  },
}, controller.signal);
const open = await registry.request(1, {
  op: "registryOpen", handle: 0x80000001, path: "Example", access: 1,
});
assert.equal(open.status, 0);
const handle = open.values[0];
const request = { op: "registryQuery", handle, name: "", capacity: 0 };
assert.equal((await registry.request(2, request)).status, 6);
assert.deepEqual(await registry.request(1, request), { status: 0, values: [1, 4] });
assert.deepEqual(queried, [{ key: { hive: "HKEY_CURRENT_USER", path: "Example", view: 64 }, name: "" }]);
const waiting = registry.request(1, { ...request, name: "wait" });
registry.release(1);
settle({ type: 4, bytes: Uint8Array.of(1, 0, 0, 0) });
assert.equal((await waiting).status, 5);
assert.equal((await registry.request(1, request)).status, 6);
controller.abort();
assert.equal((await registry.request(1, { ...request, handle: 0x80000001 })).status, 5);
console.log("Registry default values, handle isolation, and teardown checks passed");


const events = [];
const writable = guestRegistry({
  hasKey: () => true,
  readValue: (_key, name) => events.find(entry => entry.name === name)?.value,
  writeValue: (key, name, value) => { events.push({ key, name, value }); },
}, new AbortController().signal);
const write = { op: "registryWrite", handle, name: "", type: 3, bytes: Uint8Array.of(0, 255, 5) };
const queryOnly = await writable.request(2, { op: "registryOpen", handle: 0x80000001, path: "Demo", access: 1 });
assert.equal((await writable.request(2, { ...write, handle: queryOnly.values[0] })).status, 5);
const writer = await writable.request(1, { op: "registryOpen", handle: 0x80000001, path: "Demo", access: 0x2001f | 0x200 });
assert.equal(writer.status, 0);
assert.equal((await writable.request(2, { ...write, handle: writer.values[0] })).status, 6);
assert.equal((await writable.request(1, { ...write, handle: writer.values[0], bytes: new Uint8Array(65537) })).status, 223);
assert.equal((await writable.request(1, { ...write, handle: writer.values[0] })).status, 0);
assert.deepEqual(events, [{ key: { hive: "HKEY_CURRENT_USER", path: "Demo", view: 32 },
  name: "", value: { type: 3, bytes: Uint8Array.of(0, 255, 5) } }]);
assert.deepEqual(await writable.request(1, { ...request, handle: writer.values[0] }), { status: 0, values: [3, 3] });

const readOnly = guestRegistry({ hasKey: () => true, readValue: () => undefined }, new AbortController().signal);
assert.equal((await readOnly.request(1, { op: "registryOpen", handle: 0x80000001, path: "Demo", access: 2 })).status, 5);
assert.equal((await readOnly.request(1, { ...write, handle: 0x80000001 })).status, 5);
const openDemo = { op: "registryOpen", handle: 0x80000001, path: "Demo" };
for (const access of [0x80000100, 0x20000200, 0x02000200, 0x82000000]) {
  const opened = await readOnly.request(1, {...openDemo, access});
  assert.equal(opened.status,0);
  assert.equal((await readOnly.request(1,{...request,handle:opened.values[0]})).status,2);
  assert.equal((await readOnly.request(1,{...write,handle:opened.values[0]})).status,5);
}
for (const access of [0x40000000,0x10000000,0x02000002]) {
  assert.equal((await readOnly.request(1,{...openDemo,access})).status,5);
}

// On first launch a settings dialog may request KEY_ALL_ACCESS, including
// WRITE_DAC, WRITE_OWNER and KEY_CREATE_LINK. No ACL/link operation is exposed.
{
  const created=new Set();
  const saved=[];
  const provider={
    hasKey: key=>created.has(key.path),
    readValue: ()=>undefined,
    writeValue: (key,name,value)=>saved.push({key,name,value}),
    createKey: key=>{created.add(key.path);return true;},
    deleteKey: key=>created.delete(key.path) ? "deleted" : "missing",
    deleteValue: ()=>false,
  };
  const settings={...openDemo,create:true,path:"Software\\Settings",access:0xf003f};
  for (const missing of ["createKey","writeValue","deleteKey","deleteValue"]) {
    const partial=guestRegistry({...provider,[missing]:undefined},new AbortController().signal);
    assert.equal((await partial.request(1,settings)).status,5);
    assert.equal((await partial.request(1,{...settings,access:0x10000000})).status,5);
  }
  assert.equal(created.size,0);
  const complete=guestRegistry(provider,new AbortController().signal);
  const result=await complete.request(1,settings);
  assert.equal(result.status,0);
  assert.equal(result.values[1],1);
  const handle=result.values[0];
  assert.equal((await complete.request(1,{...write,handle})).status,0);
  assert.equal(saved.length,1);
  assert.equal(saved[0].key.path,settings.path);
  assert.equal((await complete.request(1,{...settings,handle,path:"Child",access:0x10000000})).status,0);
  const read=await complete.request(1,{...settings,access:0x20019});
  assert.equal((await complete.request(1,{...settings,handle:read.values[0],path:"Child"})).status,5);
  for (const access of [0x20,0x40000,0x80000,0xf007f])
    assert.equal((await complete.request(1,{...settings,access})).status,5);
  const wow=await complete.request(1,{...settings,access:0xf023f});
  assert.equal(wow.status,0);
  assert.equal((await complete.request(1,{...write,handle:wow.values[0]})).status,0);
  assert.equal(saved[1].key.view,32);
}

const genericWriter = await writable.request(1,{...openDemo,access:0x40000200});
assert.equal(genericWriter.status,0);
const nestedMax = await writable.request(1,{...openDemo,handle:genericWriter.values[0],access:0x02000000});
assert.equal(nestedMax.status,0);
assert.equal((await writable.request(1,{...request,handle:nestedMax.values[0]})).status,5);
assert.equal((await writable.request(1,{...write,handle:nestedMax.values[0]})).status,0);
console.log("Registry write authorization, generic and maximum access, view, size and raw data tests passed");

const keyNames = new Set();
const creators = guestRegistry({
  hasKey: key => keyNames.has(key.path.toLowerCase()),
  readValue: () => undefined,
  createKey(key) {
    assert.equal(key.view,32);
    const name=key.path.toLowerCase();
    const fresh=!keyNames.has(name);
    keyNames.add(name);
    return fresh;
  },
},new AbortController().signal);
const create = {op:"registryOpen",handle:0x80000001,path:"Software\\Demo",access:0x02000200,create:true};
const opens = await Promise.all([creators.request(1,create),creators.request(2,create)]);
assert.deepEqual(opens.map(r=>r.status),[0,0]);
assert.deepEqual(opens.map(r=>r.values[1]).sort(),[1,2]);
assert.deepEqual((await readOnly.request(1,create)).values.slice(1),[2]);
const denied = await creators.request(1,{...create,create:false,access:0x201});
assert.equal((await creators.request(1,{...create,handle:denied.values[0],path:"Child",access:1})).status,5);
console.log("Guest registry key creation preserves disposition, process rights and WOW64 view");

const time = 132000000001234567n;
let deleted = false;
const described = guestRegistry({
  hasKey: () => !deleted,
  readValue: () => undefined,
  enumerateValue(key,index) {
    assert.equal(key.path,"Settings");
    if (index===0) return {name:"설정",type:4,bytes:Uint8Array.of(1,2,3,4)};
  },
  enumerateKey(key,index) {
    assert.equal(key.path,"Settings");
    if (index===0) return {name:"하위키",className:"Type",lastWriteTime:time};
  },
  queryKeyInfo() {
    return {className:"Type",subkeyCount:1,maxSubkeyNameLength:5,maxSubkeyClassLength:1,
      valueCount:1,maxValueNameLength:2,maxValueDataLength:4,lastWriteTime:time};
  },
  deleteKey() { deleted = true; return "deleted"; },
},new AbortController().signal);
const openInfo = {op:"registryOpen",handle:0x80000001,path:"Settings",access:1};
const publicKey = (await described.request(1,openInfo)).values[0];
const buffer = new SharedArrayBuffer(1024);
const binary = new DataView(buffer);
const enumerate = {op:"registryEnumValue",handle:publicKey,index:0,buffer};
assert.deepEqual(await described.request(1,enumerate),{status:0,values:[28]});
assert.equal(binary.getUint32(4,true),4);
assert.equal(binary.getUint32(16,true),4);
assert.equal(binary.getUint16(20,true),"설".charCodeAt(0));
assert.equal(binary.getUint32(24,true),0x04030201);
assert.equal((await described.request(1,{...enumerate,index:1})).status,259);
assert.equal((await described.request(2,enumerate)).status,6);
const subkeys=(await described.request(1,{...openInfo,access:8})).values[0];
const enumerateKey={op:"registryEnumKey",handle:subkeys,index:0,infoClass:1,buffer};
assert.equal((await described.request(1,{...enumerateKey,handle:publicKey})).status,5);
assert.deepEqual(await described.request(1,enumerateKey),{status:0,values:[38]});
assert.equal(binary.getBigUint64(0,true),time);
assert.equal(binary.getUint32(12,true),30);
assert.equal(binary.getUint32(16,true),8);
assert.equal(binary.getUint32(20,true),6);
assert.equal(binary.getUint16(24,true),"하".charCodeAt(0));
assert.equal(binary.getUint16(30,true),"T".charCodeAt(0));
assert.deepEqual(await described.request(1,{...enumerateKey,infoClass:0}),{status:0,values:[22]});
assert.equal(binary.getUint32(12,true),6);
assert.deepEqual(await described.request(1,{...enumerateKey,infoClass:2}),{status:0,values:[52]});
assert.equal((await described.request(1,{...enumerateKey,index:1})).status,259);
assert.deepEqual(await described.request(1,{op:"registryQueryInfo",handle:publicKey,buffer}),
  {status:0,values:[52]});
assert.equal(binary.getBigUint64(0,true),time);
assert.equal(binary.getUint32(24,true),10);
assert.equal(binary.getUint16(44,true),"T".charCodeAt(0));
assert.equal((await described.request(1,{op:"registryDelete",handle:publicKey})).status,5);
// Opening a child with DELETE must not grant DELETE on the parent.
assert.equal((await described.request(1,{...openInfo,handle:publicKey,path:"",access:0x10000})).status,5);
assert.equal((await described.request(1,{op:"registryDelete",handle:publicKey})).status,5);
const deleteHandle = (await described.request(2,{...openInfo,access:0x10000})).values[0];
assert.equal((await described.request(2,{op:"registryDelete",handle:deleteHandle})).status,0);
assert.equal((await described.request(1,enumerate)).status,1018);
assert.equal((await described.request(1,{op:"registryClose",handle:publicKey})).status,0);
console.log("Registry enumeration and metadata preserve provider data and deletion invalidates live handles");

{
  const calls = [];
  let generation = 0, wait;
  const item = i => ({ name:String(i), type:3, bytes:Uint8Array.of(i,generation) });
  const child = i => ({ name:String(i), className:"", lastWriteTime:BigInt(i) });
  const paged = guestRegistry({
    hasKey: () => true,
    readValue: () => undefined,
    writeValue: () => { generation++; },
    enumerateValue(key, index) {
      calls.push(["value",index]);
      return item(index);
    },
    async enumerateValues(key, index, count) {
      assert.equal(key.path,"Settings");
      calls.push(["values",index,count]);
      const items=Array.from({length:Math.min(3,count)}, (_,n)=>item(n+index));
      if (wait) await wait.promise;
      return items;
    },
    enumerateKey(key, index) {
      calls.push(["child",index]);
      return child(index);
    },
    enumerateKeys(key, index, count) {
      calls.push(["children",index,count]);
      return index>2 ? [] : [child(index),child(index+1)];
    },
  }, new AbortController().signal);
  const open = async (access=1) => (await paged.request(1,{...openInfo,access})).values[0];
  const a=await open(), b=await open(), c=await open(8), writer=await open(2);
  const read = async (handle,index) => {
    const reply=await paged.request(1,{...enumerate,handle,index});
    assert.equal(reply.status,0);
    const start=binary.getUint32(8,true);
    return [...new Uint8Array(buffer,start,2)];
  };
  const set = () => paged.request(1,{op:"registryWrite",handle:writer,name:"update",type:3,bytes:Uint8Array.of(9)});
  assert.equal((await paged.request(1,{...enumerate,handle:c})).status,5);
  assert.equal((await paged.request(2,{...enumerate,handle:a})).status,6);
  for (let i=0;i<4;i++) assert.deepEqual(await read(a,i),[i,0]);
  assert.deepEqual(calls.splice(0),[["value",0],["values",1,64]]);
  await read(a,4);
  await read(b,5); // same key, different handle
  await read(b,6);
  await read(b,0); // restart
  await read(b,1);
  assert.deepEqual(calls.splice(0),[["values",4,64],["value",5],["values",6,64],["value",0],["values",1,64]]);
  assert.equal((await set()).status,0);
  assert.deepEqual(await read(b,2),[2,1]);
  wait=Promise.withResolvers();
  const pending=read(b,3);
  assert.equal((await set()).status,0);
  wait.resolve();
  await pending;
  wait=undefined;
  assert.deepEqual(await read(b,4),[4,2]);
  assert.deepEqual(calls.splice(0),[["value",2],["values",3,64],["value",4]]);
  for (let i=0;i<=3;i++) {
    const result=await paged.request(1,{...enumerateKey,handle:c,index:i});
    assert.equal(result.status,i===3 ? 259 : 0);
    if (!result.status) assert.equal(binary.getBigUint64(0,true),BigInt(i));
  }
  assert.deepEqual(calls.splice(0),[["child",0],["children",1,64],["children",3,64]]);
  await read(a,0xfffffffe);
  await read(a,0xffffffff);
  assert.deepEqual(calls.at(-1),["values",0xffffffff,1]);
  wait=Promise.withResolvers();
  await read(b,0);
  const late=paged.request(1,{...enumerate,handle:b,index:1});
  await paged.request(1,{op:"registryClose",handle:b});
  wait.resolve();
  assert.equal((await late).status,5);
  paged.release();
  console.log("Registry pages follow one open handle and discard stale and in-flight results");
}

const deletableValues = new Map([["", Uint8Array.of(1)], ["Keep", Uint8Array.of(2)]]);
const deleteOnly = guestRegistry({
  hasKey: key => key.path === "Settings",
  readValue: (_key,name) => deletableValues.has(name) ? {type:3,bytes:deletableValues.get(name)} : undefined,
  deleteValue: (key,name) => {
    assert.equal(key.path,"Settings");
    return deletableValues.delete(name);
  },
},new AbortController().signal);
const valueQueryHandle = (await deleteOnly.request(1,openInfo)).values[0];
const valueDeleteHandle = (await deleteOnly.request(1,{...openInfo,access:2})).values[0];
const deleteValue = {op:"registryDeleteValue",handle:valueDeleteHandle,name:""};
assert.equal((await deleteOnly.request(1,{...deleteValue,handle:valueQueryHandle})).status,5);
assert.equal((await deleteOnly.request(2,deleteValue)).status,6);
assert.equal((await readOnly.request(1,{...deleteValue,handle:0x80000001})).status,5);
assert.equal((await deleteOnly.request(1,{...write,handle:valueDeleteHandle})).status,5);
assert.equal((await deleteOnly.request(1,deleteValue)).status,0);
assert.equal((await deleteOnly.request(1,deleteValue)).status,2);
assert.deepEqual([...deletableValues.keys()],["Keep"]);
console.log("Registry value deletion needs its own provider capability and value-set rights");

const watched = guestRegistry({
  hasKey: () => true,
  readValue: () => undefined,
  writeValue: () => {},
},new AbortController().signal);
const baseWatchKey = (await watched.request(1,{...openInfo,access:0x13})).values[0];
const childWatchKey = (await watched.request(2,{...openInfo,path:"Settings\\Child",access:0x202})).values[0];
const otherView = (await watched.request(2,{...openInfo,path:"Settings\\Child",access:2})).values[0];
const readWatchKey = (await watched.request(1,openInfo)).values[0];
const notify = {op:"registryNotify",handle:baseWatchKey,filter:4,thread:17,subtree:true};
assert.equal((await readOnly.request(1,{...notify,handle:0x80000001})).status,50);
assert.equal((await watched.request(1,{...notify,handle:readWatchKey})).status,5);
assert.equal((await watched.request(1,{...notify,filter:0})).status,87);
const [subscription] = (await watched.request(1,notify)).values;
const awaitChange = {op:"registryNotifyWait",subscription};
assert.equal((await watched.request(2,awaitChange)).status,6);
let notified=false;
const changed=watched.request(1,awaitChange).then(reply=>{notified=true;return reply;});
assert.equal((await watched.request(2,{...write,handle:childWatchKey})).status,0);
assert.equal(notified,false);
assert.equal((await watched.request(2,{...write,handle:otherView})).status,0);
assert.equal((await changed).status,0);
assert.equal((await watched.request(1,awaitChange)).status,6);
const watchThreadBound=(await watched.request(1,{...notify,subtree:false})).values[0];
const watchThreadAgnostic=(await watched.request(1,{...notify,filter:0x10000004,subtree:false})).values[0];
const threadBound=watched.request(1,{...awaitChange,subscription:watchThreadBound});
let agnosticNotified=false;
const threadAgnostic=watched.request(1,{...awaitChange,subscription:watchThreadAgnostic})
  .then(reply=>{agnosticNotified=true;return reply;});
watched.releaseThread(1,17);
assert.equal((await threadBound).status,0);
assert.equal(agnosticNotified,false);
assert.equal((await watched.request(1,{op:"registryClose",handle:baseWatchKey})).status,0);
assert.equal((await threadAgnostic).status,0);
console.log("Registry notifications respect view, filter, process, thread and key lifecycle");
