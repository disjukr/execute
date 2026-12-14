import assert from "node:assert/strict";
import {test} from "node:test";
import {createGuestPipes} from "../browser/guest-pipes.js";

function fixture() {
  const pipes=createGuestPipes((response,status,values)=>Object.assign(response,{status,values}));
  function call(op,handle,args={},pid=32) {
    const response={};
    pipes.request(pid,response,{op,handle,...args});
    return response;
  }
  return {pipes,call};
}

test("duplex NPFS endpoints preserve data, access and pending reads until the last close",()=>{
  const {call}=fixture();
  const open=(root,name,create)=>call("pipeOpen",0,{access:0xc0100000,name,root,create}).values[0];
  const directory=open(0,"\\Device\\NamedPipe\\",false);
  const server=open(directory,"",true),client=open(server,"",false);
  const args={count:5,inline:new SharedArrayBuffer(5)};
  const read=call("fileBeginRead",client,args);
  assert.equal(read.status,undefined);
  assert.equal(call("fileWrite",server,{bytes:new Uint8Array([1,2,3])},44).status,6);
  assert.equal(call("fileWrite",server,{bytes:new Uint8Array([1,2,3])}).status,0);
  assert.deepEqual(read.values,[0,3,0,2]);
  assert.deepEqual([...new Uint8Array(args.inline)],[1,2,3,0,0]);
  const dup=call("pipeDuplicate",client,{same:true,inherit:1}).values[0];
  assert.equal(call("fileClose",client).status,0);
  assert.equal(call("pipeFlags",dup).values[0],1);
  const blocked=call("fileBeginRead",server,args);
  assert.equal(blocked.status,undefined);
  call("fileClose",dup);
  assert.equal(blocked.status,109);
  assert.equal(call("fileClose",client).status,6);
});

test("byte pipe backpressure, peek, directional access and cancellation",()=>{
  const {call,pipes}=fixture();
  const [read,write]=call("pipePair",0,{size:4096}).values;
  const bytes=Uint8Array.from({length:5000},(_,i)=>i);
  const args={count:1024,inline:new SharedArrayBuffer(1024)};
  assert.equal(call("fileWrite",read,{bytes}).status,5);
  assert.equal(call("fileBeginRead",write,args).status,5);
  const blocked=call("fileWrite",write,{bytes});
  assert.equal(blocked.status,undefined);
  assert.deepEqual(call("pipePeek",read,args).values,[1024,4096]);
  assert.equal(call("fileBeginRead",read,args).status,0);
  assert.deepEqual(new Uint8Array(args.inline),bytes.slice(0,1024));
  assert.equal(blocked.values[0],5000);
  assert.equal(call("fileBeginRead",read,{count:5000,inline:new SharedArrayBuffer(5000)}).values[1],3976);
  const cancelled=call("fileBeginRead",read,args);
  call("pipeCancel",read);
  assert.equal(cancelled.status,995);
  pipes.release(32);
  assert.equal(call("pipeFlags",write).status,6);
});

test("inherited handles use the child namespace, allow-list and endpoint lifetime",()=>{
  const {call,pipes}=fixture();
  const [read,write]=call("pipePair",0,{size:4096,inherit:1}).values;
  const other=call("pipeDuplicate",write,{same:true}).values[0];
  pipes.inherit(32,44,{inherit:true,handles:[write,other]});
  pipes.inherit(32,48,{inherit:false,handles:[write]});
  assert.equal(call("pipeFlags",other,{},44).status,6);
  assert.equal(call("pipeFlags",read,{},44).status,6);
  assert.equal(call("pipeFlags",write,{},48).status,6);
  assert.equal(call("fileClose",write).status,0);
  assert.equal(call("fileClose",other).status,0);
  const args={count:1,inline:new SharedArrayBuffer(1)};
  const pending=call("fileBeginRead",read,args);
  assert.equal(pending.status,undefined);
  assert.equal(call("fileWrite",write,{bytes:Uint8Array.of(42)},44).status,0);
  assert.equal(pending.status,0);
  assert.equal(new Uint8Array(args.inline)[0],42);
  pipes.release(44);
  assert.equal(call("fileBeginRead",read,args).status,109);
  pipes.release(32);
});

test("overlapped pipe completions publish data before signaling and cancel only the requested I/O",()=>{
  const signals=[];
  const pipes=createGuestPipes((caller,status,values)=>{
    assert.equal(caller.status,undefined,"each request receives one reply");
    Object.assign(caller,{status,values});
  },{
    acquire(pid,tid,h) { assert.equal(pid,32); assert.equal(tid,36); return h+100; },
    release(pid,event) { signals.push([pid,event]); },
  });
  function call(op,handle,args={}) {
    const caller={tid:36};
    pipes.request(32,caller,{op,handle,...args});
    return caller;
  }
  const [read,write]=call("pipePair",0,{size:4096}).values;
  const issue=(address,event)=>{
    const field=()=>new BigUint64Array(new SharedArrayBuffer(8));
    const io={address,event,status:field(),information:field(),
      pages:[1,3].map(n=>new Uint8Array(new SharedArrayBuffer(n)))};
    io.status[0]=0x103n;
    const result=call("fileBeginRead",read,{count:4,io});
    return {result,io};
  };
  const a=issue(1232n,48),b=issue(1248n,52);
  assert.equal(a.result.status,997);
  assert.equal(b.result.status,997);
  assert.equal(call("pipeCancel",read,{address:1248n}).status,0);
  assert.equal(b.io.status[0],0xc0000120n);
  assert.equal(a.io.status[0],0x103n);
  assert.equal(call("pipeCancel",read,{address:1248n}).status,1168);
  assert.equal(call("fileWrite",write,{bytes:Uint8Array.of(42,43,44,45,46)}).status,0);
  assert.equal(a.io.status[0],0n);
  assert.equal(a.io.information[0],4n);
  assert.deepEqual(a.io.pages.flatMap(view=>[...view]),[42,43,44,45]);
  const c=issue(1264n,56);
  assert.equal(c.result.status,0);
  assert.equal(c.result.values[0],1);
  assert.equal(c.io.pages[0][0],46);
  const d=issue(1280n,60);
  assert.equal(call("fileClose",write).status,0);
  assert.equal(d.io.status[0],0xc000014bn);
  assert.deepEqual(signals,[[32,152],[32,148],[32,156],[32,160]]);
});
