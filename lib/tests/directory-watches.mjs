import assert from "node:assert/strict";
import {test} from "node:test";
import {MessageChannel} from "node:worker_threads";
import {guestDirectoryWatches} from "../browser/guest-directory-watches.ts";
import {attachDirectoryWatchHost,createDirectoryWatchClient,DirectoryWatchError} from "../browser/directory-watch-transport.ts";
import {directoryReadBroker} from "../browser/directory-read-broker.ts";
import {memoryFileSystem} from "../browser/file-system.ts";
import {guestFiles} from "../browser/guest-files.ts";

const tick=()=>new Promise(resolve=>setTimeout(resolve,1));
async function eventually(condition) {
  for (let i=0;!condition() && i<200;i++) await tick();
  assert.ok(condition(),"waited for the provider to consume the test stream");
}
function source() {
  let waiter, buffer=[], done=false, error;
  const state={nextCount:0,returned:0};
  function resume() {
    if (!waiter || (!buffer.length && !done && !error)) return;
    const {resolve,reject}=waiter;
    waiter=undefined;
    if (error) reject(error);
    else if (buffer.length) resolve({done:false,value:buffer.shift()});
    else resolve({done:true});
  }
  return {
    state,
    emit(...values) { buffer.push(...values); resume(); },
    end() { done=true; resume(); },
    fail() { error=Error("private provider error"); resume(); },
    get waiting(){ return !!waiter; },
    [Symbol.asyncIterator]() { return this; },
    next() {
      state.nextCount++;
      return new Promise((resolve,reject)=>{ waiter={resolve,reject}; resume(); });
    },
    return() { state.returned++; this.end(); return Promise.resolve({done:true}); },
  };
}
function open(w,pid,id,path,recursive) { return w.request(pid,{action:"open",id,path,recursive}); }
function read(w,pid,id) { return w.request(pid,{action:"read",id}); }
function close(w,pid,id) { return w.request(pid,{action:"close",id}); }

test("requires an explicit ready watch and confines normalized direct/recursive events", async () => {
  let calls=0, ready;
  const feed=source(), recursiveFeed=source(), pending=new Promise(resolve=>{ready=resolve});
  const w=guestDirectoryWatches({readFile(){}, watchDirectory(path,options) {
    calls++;
    assert.equal(path,"C:\\Docs");
    return options.recursive ? Promise.resolve(recursiveFeed) : pending;
  }});
  assert.equal(calls,0);
  for (const path of ["Docs", "C:Docs", "C:\\Docs\\..", "\\\\server\\D", "C:\\Docs:stream",
    "C:\\Docs\\NUL.test", "C:\\Docs\\CON .txt", "C:\\Docs."]) {
    assert.deepEqual(await open(w,1,1,path),{status:"invalid"});
  }
  const opening=open(w,1,1,"c:/Docs//");
  let opened=false;
  void opening.then(()=>{opened=true;});
  assert.equal(calls,1);
  await tick();
  assert.equal(opened,false);
  assert.deepEqual(await read(w,1,1),{status:"busy"});
  assert.deepEqual(await read(w,2,1),{status:"invalid"});
  ready(feed);
  assert.deepEqual(await opening,{status:"ok"});
  assert.deepEqual(await open(w,2,1,"C:\\Docs",true),{status:"ok"});
  feed.emit({kind:"added",path:"C:\\Docs2\\nearby"},
    {kind:"added",path:"C:\\Docs\\nested\\secret.txt"}, {kind:"added",path:"C:\\Docs\\..\\escape"},
    {kind:"added",path:"c:/DOCS/visible.txt",entryKind:"file"},
    {kind:"changed",path:"c:/Docs/visible.txt"}, {kind:"changed",path:"c:/Docs/visible.txt"});
  await eventually(()=>feed.state.nextCount===7);
  assert.deepEqual(await read(w,1,1),{status:"ok",events:[
    {kind:"added",path:"C:\\DOCS\\visible.txt",entryKind:"file"},
    {kind:"changed",path:"C:\\Docs\\visible.txt"},
  ]});
  recursiveFeed.emit({kind:"renamed",from:"C:/Docs/old/name",to:"C:/Docs/new/name",entryKind:"directory"});
  assert.deepEqual(await read(w,2,1),{status:"ok",events:[
    {kind:"renamed",from:"C:\\Docs\\old\\name",to:"C:\\Docs\\new\\name",entryKind:"directory"},
  ]});
  assert.deepEqual(await close(w,1,1),{status:"ok"});
  assert.equal(feed.state.returned,1);
  assert.equal(recursiveFeed.state.returned,0);
  w.release();
  assert.equal(recursiveFeed.state.returned,1);
});

test("retains queued events and rescans on an out-of-scope rename", async () => {
  const feed=source();
  const w=guestDirectoryWatches({readFile(){},async watchDirectory(){return feed;}});
  assert.deepEqual(await open(w,1,1,"D:\\Work",true),{status:"ok"});
  const burst=Array.from({length:80},(_,i)=>({kind:"changed",path:"D:\\Work\\"+i}));
  feed.emit(...burst);
  await eventually(()=>feed.state.nextCount===81);
  assert.deepEqual(await read(w,1,1),{status:"ok",events:burst});
  feed.emit({kind:"removed",path:"D:\\Work\\before"},{kind:"added",path:"D:\\Work\\after"});
  await eventually(()=>feed.state.nextCount===83);
  assert.deepEqual(await read(w,1,1),{status:"ok",events:[
    {kind:"removed",path:"D:\\Work\\before"},{kind:"added",path:"D:\\Work\\after"},
  ]});
  const pending=read(w,1,1);
  assert.deepEqual(await read(w,1,1),{status:"busy"});
  feed.emit({kind:"renamed",from:"D:\\Work\\tracked",to:"D:\\Other\\private"});
  assert.deepEqual(await pending,{status:"ok",events:[{kind:"rescan"}]});
  w.release();
});

test("readiness cancellation clears owner resources even if the provider resolves late", async () => {
  const feed=source(), other=source();
  let first, firstSignal, otherSignal;
  const w=guestDirectoryWatches({readFile(){},watchDirectory(path,{signal}) {
    if (path.endsWith("Pending")) {
      firstSignal=signal;
      return new Promise(resolve=>{first=resolve;});
    }
    otherSignal=signal;
    return Promise.resolve(other);
  }});
  const opening=open(w,9,3,"C:\\Pending");
  assert.deepEqual(await open(w,10,3,"C:\\Other"),{status:"ok"});
  w.release(9);
  assert.equal(firstSignal.aborted,true);
  assert.equal(otherSignal.aborted,false);
  assert.deepEqual(await opening,{status:"canceled"});
  assert.deepEqual(await open(w,9,4,"C:\\Other"),{status:"canceled"});
  first(feed);
  await eventually(()=>feed.state.returned===1);
  assert.equal(feed.state.nextCount,0);
  const waiting=read(w,10,3);
  w.release();
  assert.equal(otherSignal.aborted,true);
  assert.deepEqual(await waiting,{status:"canceled"});
  assert.equal(other.state.returned,1);
});

test("a provider failure/terminal iteration is not a successful empty event response", async () => {
  let selected=source();
  const w=guestDirectoryWatches({readFile(){},async watchDirectory(){return selected;}});
  assert.deepEqual(await open(w,1,1,"C:\\Docs"),{status:"ok"});
  const readFailure=read(w,1,1);
  selected.fail();
  assert.deepEqual(await readFailure,{status:"failed"});
  assert.equal(selected.state.returned,1);
  selected=source();
  assert.deepEqual(await open(w,1,2,"C:\\Docs"),{status:"ok"});
  selected.emit({kind:"added",path:"C:\\Docs\\last"});
  selected.end();
  await eventually(()=>selected.state.nextCount===2);
  assert.deepEqual(await read(w,1,2),{status:"ok",events:[{kind:"added",path:"C:\\Docs\\last"}]});
  assert.deepEqual(await read(w,1,2),{status:"ended"});
  assert.equal(selected.state.returned,0);
  const unsupported=guestDirectoryWatches({readFile(){}});
  assert.deepEqual(await open(unsupported,1,1,"C:\\Docs"),{status:"unsupported"});
});

test("MessagePort transport interrupts open and pending next, controls owner scope and tombstones", async t=>{
  const {port1,port2}=new MessageChannel();
  const late=source(), feed=source(), second=source();
  let deliverLate, lateSignal, calls=0;
  const host=attachDirectoryWatchHost(port1,{readFile(){},watchDirectory(path,{signal}) {
    if (path.endsWith("Late")) {
      lateSignal=signal;
      return new Promise(resolve=>{deliverLate=resolve;});
    }
    return Promise.resolve(calls++ ? second : feed);
  }});
  const client=createDirectoryWatchClient(port2);
  t.after(()=>{ client.dispose(); host.dispose(); port1.close(); port2.close(); });
  const abort=new AbortController();
  const opening=client.watchDirectory(5,"C:\\Late",{signal:abort.signal});
  const aborted=assert.rejects(opening,{name:"AbortError"});
  await eventually(()=>lateSignal);
  abort.abort();
  await aborted;
  assert.equal(lateSignal.aborted,true);
  deliverLate(late);
  await eventually(()=>late.state.returned===1);
  assert.equal(late.state.nextCount,0);

  const scope=new AbortController();
  const stream=await client.watchDirectory(5,"C:\\Docs",{signal:scope.signal});
  const unrelated=await client.watchDirectory(6,"C:\\Docs",{signal:scope.signal});
  const read1=stream.next(), read2=stream.next();
  await tick();
  feed.emit({kind:"added",path:"C:\\Docs\\one"});
  assert.deepEqual(await read1,{done:false,value:{kind:"added",path:"C:\\Docs\\one"}});
  assert.deepEqual(await stream.return(),{done:true,value:undefined});
  assert.deepEqual(await read2,{done:true,value:undefined});
  await eventually(()=>feed.state.returned===1);
  assert.equal(second.state.returned,0);
  const waiting=unrelated.next();
  host.releaseProcess(6);
  assert.deepEqual(await waiting,{done:true,value:undefined});
  assert.equal(second.state.returned,1);
  await assert.rejects(client.watchDirectory(6,"C:\\Docs",{signal:scope.signal}),
    error=>error instanceof DirectoryWatchError && error.status==="canceled");
});

test("session disposal clears a reader and cancels another provider that has not opened yet", async t=>{
  const {port1,port2}=new MessageChannel();
  const feed=source(), late=source();
  let lateSignal,deliverLate;
  const host=attachDirectoryWatchHost(port1,{readFile(){},watchDirectory(path,{signal}) {
    if (path.endsWith("Pending")) {
      lateSignal=signal;
      return new Promise(resolve=>{deliverLate=resolve;});
    }
    return Promise.resolve(feed);
  }});
  const client=createDirectoryWatchClient(port2);
  t.after(()=>{ client.dispose(); host.dispose(); port1.close(); port2.close(); });
  const live=await client.watchDirectory(7,"C:/Live",{signal:new AbortController().signal});
  const waiting=live.next();
  const opening=client.watchDirectory(8,"C:/Pending",{signal:new AbortController().signal});
  const canceled=assert.rejects(opening,error=>error instanceof DirectoryWatchError && error.status==="canceled");
  await eventually(()=>lateSignal);
  host.dispose();
  assert.deepEqual(await waiting,{done:true,value:undefined});
  await canceled;
  assert.equal(lateSignal.aborted,true);
  assert.equal(feed.state.returned,1);
  deliverLate(late);
  await eventually(()=>late.state.returned===1);
  assert.equal(late.state.nextCount,0);
});

test("watchable directory grants require LIST_DIRECTORY, including across process duplicates",async t=>{
  const fs=memoryFileSystem({"C:\\Docs\\a.txt":new Uint8Array()},{watchChanges:true,trackTimes:true});
  const files=guestFiles(fs);
  t.after(()=>files.release());
  const open=path=>files.request(1,{op:"fileOpen",path,mode:3,access:1,share:7,
      allowDirectory:true,asynchronous:true});
  const query=(pid,handle)=>files.request(pid,{op:"fileWatchInfo",handle});
  const handle=(await open("C:\\Docs")).values[0];
  assert.equal((await query(1,handle)).directory,"C:\\Docs");
  assert.equal((await query(2,handle)).status,6);
  const copy=await files.request(1,{op:"fileDuplicate",handle,target:2,access:0,options:0,inherit:false});
  assert.equal((await query(2,copy.values[0])).status,5);
  const file=(await open("C:\\Docs\\a.txt")).values[0];
  assert.equal((await query(1,file)).status,267);
  assert.ok(fs.stat("C:\\Docs\\a.txt").lastWriteTime>116444736000000000n);
});

test("directory reads publish relative UTF-16 records across pages, filter by change and cancel on close",async t=>{
  const fs=memoryFileSystem({"C:\\Docs\\Child\\seed":new Uint8Array()},{watchChanges:true});
  const {port1,port2}=new MessageChannel();
  const host=attachDirectoryWatchHost(port1,fs);
  const client=createDirectoryWatchClient(port2);
  const log=[];
  const broker=directoryReadBroker(client,{
    acquire(pid,tid,handle){assert.equal(handle,21);return 36;},
    release(pid,handle,signal){log.push([pid,handle,signal]);},
    post(...args){log.push(args);},
  });
  t.after(()=>{broker.release(1);client.dispose();host.dispose();port1.close();port2.close();});
  const data=new Uint8Array(new SharedArrayBuffer(128));
  const word=()=>new BigUint64Array(new SharedArrayBuffer(8));
  const io={event:21,skipPort:false,address:123n,status:word(),information:word(),
    pages:[data.subarray(0,7),data.subarray(7)]};
  const call=(filter,handle=41,recursive=true)=>broker.read(1,5,{handle,count:data.length,filter,recursive,io},"C:\\Docs");
  assert.equal(await call(1),0);
  assert.equal(await call(1),87);
  fs.createDirectory("C:\\Docs\\Other");
  fs.writeFile("C:\\Docs\\Child\\한글.txt",new Uint8Array(1));
  await eventually(()=>log.length===2);
  assert.deepEqual(log,[[1,36,true],[1,41,123n,0,36]]);
  assert.equal(io.status[0],0n);
  assert.equal(io.information[0],36n);
  const view=new DataView(data.buffer);
  assert.equal(view.getUint32(4,true),1);
  assert.equal(new TextDecoder("utf-16le").decode(data.slice(12,36)),"Child\\한글.txt");
  log.length=0;
  // Rearming with a different filter and scope still watches file names in subdirectories.
  assert.equal(await call(2,41,false),0);
  fs.createDirectory("C:\\Docs\\Ignored");
  fs.writeFile("C:\\Docs\\Child\\next.txt",new Uint8Array());
  await eventually(()=>log.length===2);
  assert.equal(view.getUint32(4,true),1);
  assert.equal(new TextDecoder("utf-16le").decode(data.slice(12,12+view.getUint32(8,true))),"Child\\next.txt");
  log.length=0;
  assert.equal(await call(8,45),0);
  fs.setFileAttributes("C:\\Docs\\Child\\seed",0x20);
  fs.writeFile("C:\\Docs\\Child\\seed",new Uint8Array(1));
  await eventually(()=>log.length===2);
  assert.equal(view.getUint32(4,true),3);
  assert.equal(log[1][1],45);
  log.length=0;
  assert.equal(await call(1),0);
  assert.equal(broker.cancel(1,6,41,0n,true),1168);
  assert.equal(broker.cancel(1,5,41,124n,false),1168);
  broker.close(1,41);
  assert.deepEqual(log,[[1,36,true],[1,41,123n,0xc0000120,0]]);
  assert.equal(io.status[0],0xc0000120n);
  log.length=0;
  assert.equal(await call(1,49),0);
  fs.writeFile("C:\\Docs\\"+"A".repeat(100),new Uint8Array());
  await eventually(()=>log.length===2);
  assert.equal(io.information[0],0n);
  assert.deepEqual(log,[[1,36,true],[1,49,123n,0,0]]);
});

test("directory reads keep every record that fits the original byte capacity",async t=>{
  const feed=source(), completions=[];
  const broker=directoryReadBroker({async watchDirectory(){return feed;}},{
    post(...args){completions.push(args);},
  });
  t.after(()=>{broker.release(1);feed.end();});
  const data=new Uint8Array(new SharedArrayBuffer(16*1024*1024+4));
  const word=()=>new BigUint64Array(new SharedArrayBuffer(8));
  const io={event:0,skipPort:false,address:123n,status:word(),information:word(),pages:[data]};
  const read=()=>broker.read(1,5,{handle:41,count:data.length,filter:1,recursive:false,io},"C:\\Docs");
  assert.equal(await read(),0);
  feed.emit(...Array.from({length:1026},(_,i)=>({kind:"added",entryKind:"file",path:"C:\\Docs\\"+String(i).padStart(4,"0")})));
  await eventually(()=>feed.state.nextCount===1027);
  assert.equal(io.information[0],20n);
  assert.equal(await read(),0);
  assert.equal(io.information[0],1025n*20n);
  const view=new DataView(data.buffer);
  assert.equal(view.getUint32(0,true),20);
  assert.equal(view.getUint32(1024*20,true),0);
  assert.equal(new TextDecoder("utf-16le").decode(data.slice(1024*20+12,1025*20)),"1025");
  assert.equal(completions.length,2);
});

test("memory watches retain bursts until the reader consumes them",async t=>{
  const fs=memoryFileSystem({"C:\\Docs\\seed":new Uint8Array()},{watchChanges:true});
  const abort=new AbortController();
  t.after(()=>abort.abort());
  const stream=await fs.watchDirectory("C:\\Docs",{signal:abort.signal});
  const events=stream[Symbol.asyncIterator]();
  for (let i=0;i<80;i++) fs.writeFile("C:\\Docs\\"+i,new Uint8Array());
  for (let i=0;i<80;i++) {
    const {value}=await events.next();
    assert.equal(value.kind,"added");
    assert.equal(value.path,"C:\\Docs\\"+i);
  }
});
