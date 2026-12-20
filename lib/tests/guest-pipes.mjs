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

test("NUL discards writes, reads EOF and follows character handle lifetimes",()=>{
  const {call,pipes}=fixture();
  const open=(access,mode=3)=>call("nullOpen",0,{access,mode,share:3,inherit:true});
  const h=open(0xc0000000).values[0];
  assert.deepEqual(call("pipeFlags",h).values,[1,1]);
  const write={bytes:new Uint8Array([1,2,3])};
  assert.deepEqual(call("fileWrite",h,write),{status:0,values:[3]});
  assert.equal(call("fileFlush",h).status,1);
  const read={count:3,inline:new SharedArrayBuffer(3)};
  assert.deepEqual(call("fileBeginRead",h,read),{status:0,values:[0,0,0,2]});
  assert.equal(call("pipePeek",h,read).status,1);
  assert.equal(call("fileWrite",h,write,44).status,6);
  pipes.inherit(32,44,{inherit:true,handles:[h]});
  assert.equal(call("fileClose",h).status,0);
  assert.equal(call("fileWrite",h,write).status,6);
  assert.equal(call("fileWrite",h,write,44).status,0);
  const [status,copy]=pipes.duplicate(44,32,h,0x80000000,0,1);
  assert.equal(status,0);
  assert.equal(call("fileWrite",copy,write).status,5);
  assert.equal(call("fileBeginRead",copy,read).status,0);
  assert.equal(call("fileBeginRead",open(0x40000000).values[0],read).status,5);
  assert.equal(open(0xc0000000,5).status,1);
  assert.equal(open(0xc0000000,0).status,87);
  pipes.release(32);
  pipes.release(44);
});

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

test("remote pipe transfer keeps queued bytes and drops only the source reference",()=>{
  const {call,pipes}=fixture();
  const [reader,writer]=call("pipePair",0).values;
  assert.equal(call("fileWrite",writer,{bytes:Uint8Array.of(42)}).status,0);
  assert.deepEqual(pipes.duplicate(44,32,reader,0,0,2),[0xc0000008]);
  assert.deepEqual(pipes.duplicate(32,44,reader,0x40000000,0,0),[0xc0000022]);
  assert.equal(call("pipeFlags",reader,{mask:2,flags:2}).status,0);
  assert.deepEqual(pipes.duplicate(32,44,reader,0,0,3),[0xc0000235]);
  assert.equal(call("pipeFlags",reader,{mask:2,flags:0}).status,0);
  const [status,copy]=pipes.duplicate(32,44,reader,0,2,3);
  assert.equal(status,0);
  assert.equal(call("fileClose",reader).status,6);
  assert.equal(call("fileClose",copy).status,6);
  assert.equal(call("pipeFlags",copy,{},44).values[0],1);
  pipes.release(32);
  const args={count:1,inline:new SharedArrayBuffer(1)};
  assert.equal(call("fileBeginRead",copy,args,44).status,0);
  assert.equal(new Uint8Array(args.inline)[0],42);
  assert.equal(call("fileBeginRead",copy,args,44).status,109);
  pipes.release(44);
});

test("named pipe metadata follows opener identity through transfer and reconnection",()=>{
  const {call,pipes}=fixture();
  const name="\\Device\\NamedPipe\\metadata";
  const server=call("pipeOpen",0,{access:0xc0100000,create:true,name,message:true,
    inbound:8192,outbound:16384,instances:3,share:3}).values[0];
  const buffer=new SharedArrayBuffer(40);
  const local=(handle,pid)=>{
    assert.equal(call("pipeLocal",handle,{buffer},pid).status,0);
    return Array.from(new Uint32Array(buffer));
  };
  assert.deepEqual(local(server,32),[1,2,3,1,8192,0,16384,16384,2,1]);
  assert.equal(call("pipeProcess",server).status,233);
  const client=call("pipeOpen",0,{access:0xc0100000,name},44).values[0];
  assert.deepEqual(local(client,44),[1,2,3,1,8192,0,16384,8192,3,0]);
  const [status,copy]=pipes.duplicate(44,48,client,0,0,3);
  assert.equal(status,0);
  assert.deepEqual(pipes.queryObject(48,copy,0),[0x12019f,1,1,0]);
  assert.equal(call("pipeProcess",server).values[0],44);
  assert.equal(call("pipeProcess",copy,{server:true},48).values[0],32);
  assert.equal(call("pipeDisconnect",server).status,0);
  assert.equal(call("pipeProcess",server).status,233);
  const listening=call("pipeConnect",server);
  assert.equal(call("pipeOpen",0,{access:0xc0100000,name},52).status,0);
  assert.equal(listening.status,0);
  assert.equal(call("pipeProcess",server).values[0],52);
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
  assert.deepEqual(call("pipePeek",read,args).values,[1024,5000]);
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

for (const bits of [32,64]) test(bits+"-bit overlapped pipe reads publish data before signaling and cancel only the requested I/O",()=>{
  const word=bits===32 ? Number : BigInt;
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
    const Field=bits===32 ? Uint32Array : BigUint64Array;
    const field=()=>new Field(new SharedArrayBuffer(bits/8));
    const io={address,event,status:field(),information:field(),
      pages:[1,3].map(n=>new Uint8Array(new SharedArrayBuffer(n)))};
    io.status[0]=word(0x103);
    const result=call("fileBeginRead",read,{count:4,io});
    return {result,io};
  };
  const a=issue(1232n,48),b=issue(1248n,52);
  assert.equal(a.result.status,997);
  assert.equal(b.result.status,997);
  assert.equal(call("pipeCancel",read,{address:1248n}).status,0);
  assert.equal(b.io.status[0],word(0xc0000120));
  assert.equal(a.io.status[0],word(0x103));
  assert.equal(call("pipeCancel",read,{address:1248n}).status,1168);
  assert.equal(call("fileWrite",write,{bytes:Uint8Array.of(42,43,44,45,46)}).status,0);
  assert.equal(a.io.status[0],word(0));
  assert.equal(a.io.information[0],word(4));
  assert.deepEqual(a.io.pages.flatMap(view=>[...view]),[42,43,44,45]);
  const c=issue(1264n,56);
  assert.equal(c.result.status,0);
  assert.equal(c.result.values[0],1);
  assert.equal(c.io.pages[0][0],46);
  const d=issue(1280n,60);
  assert.equal(call("fileClose",write).status,0);
  assert.equal(d.io.status[0],word(0xc000014b));
  assert.deepEqual(signals,[[32,152],[32,148],[32,156],[32,160]]);
});

test("completion modes suppress inline success but preserve explicit events and pending completions",()=>{
  const packets=[],signals=[];
  const pipes=createGuestPipes((caller,status,values)=>Object.assign(caller,{status,values}),{
    acquire(pid,tid,h) {return h;},
    release(pid,event) {signals.push(event);},
    retainPort(tid,port) {return port;},
    post(...args) {packets.push(args);},
  });
  const call=(op,handle,args={})=>{
    const caller={tid:36};
    pipes.request(32,caller,{op,handle,...args});
    return caller;
  };
  const [reader,writer]=call("pipePair",0,{size:64}).values;
  assert.equal(call("pipeBindPort",reader,{port:8,key:12n}).status,0);
  const issue=address=>{
    const field=()=>new BigUint64Array(new SharedArrayBuffer(8));
    const io={address,event:40,status:field(),information:field(),pages:[new Uint8Array(new SharedArrayBuffer(1))]};
    return call("fileBeginRead",reader,{count:1,io}).status;
  };
  assert.equal(call("fileWrite",writer,{bytes:Uint8Array.of(1,2)}).status,0);
  assert.equal(issue(16n),0);
  assert.equal(call("pipeCompletionModes",reader,{flags:4}).status,87);
  assert.equal(call("pipeCompletionModes",reader,{flags:1}).status,0);
  assert.equal(call("pipeCompletionModes",reader,{flags:2}).status,0);
  assert.equal(issue(32n),0);
  assert.equal(issue(48n),997);
  assert.equal(call("fileWrite",writer,{bytes:Uint8Array.of(3)}).status,0);
  assert.deepEqual(packets,[[8,12n,16n,0n,1],[8,12n,48n,0n,1]]);
  assert.deepEqual(signals,[40,40,40]);
});

test("named pipe instances, waiters and reconnect keep the old client disconnected",()=>{
  const {call}=fixture();
  const name="\\Device\\NamedPipe\\Test";
  const spec={root:0,name,access:0xc0100000,create:true,instances:2,share:3};
  const make=()=>call("pipeOpen",0,spec);
  const open=()=>call("pipeOpen",0,{...spec,name:name.toLowerCase(),create:false},64);
  const a=make().values[0];
  const listen=call("pipeConnect",a);
  assert.equal(listen.status,undefined);
  const first=open().values[0];
  assert.equal(listen.status,0);
  assert.equal(call("pipeConnect",a).status,535);
  const waiting=call("pipeWait",0,{name:"test",timeout:0xffffffff});
  assert.equal(waiting.status,undefined);
  const b=make().values[0];
  assert.equal(waiting.status,0);
  assert.equal(make().status,231);
  assert.equal(open().status,0);
  assert.equal(open().status,231);
  assert.equal(call("pipeClientContext",first,{},64).status,1);
  assert.equal(call("pipeClientContext",a).status,1368);
  assert.equal(call("fileWrite",first,{bytes:Uint8Array.of(7)},64).status,0);
  assert.equal(call("pipePeek",a,{count:1,inline:new SharedArrayBuffer(1)}).status,0);
  assert.equal(call("pipeClientContext",a).status,1368);
  assert.equal(call("fileBeginRead",a,{count:1,inline:new SharedArrayBuffer(1)}).status,0);
  assert.equal(call("pipeClientContext",a).status,0);
  const pending=call("fileBeginRead",first,{count:2,inline:new SharedArrayBuffer(2)},64);
  assert.equal(call("pipeDisconnect",a).status,0);
  assert.equal(pending.status,233);
  assert.equal(open().status,231);
  assert.equal(call("pipeMode",a,{mode:1}).status,0);
  assert.equal(call("pipeConnect",a).status,536);
  assert.equal(open().status,0);
  assert.equal(call("pipeClientContext",a).status,1368);
  assert.equal(call("fileWrite",first,{bytes:Uint8Array.of(1)},64).status,233);
  assert.equal(call("fileBeginRead",a,{count:1,inline:new SharedArrayBuffer(1)}).status,232);
  assert.equal(call("pipeMode",a,{mode:2}).status,87);
  call("fileClose",a);
  call("fileClose",b);
  assert.equal(call("pipeWait",0,{name:"test",timeout:1}).status,2);
});

test("message pipes preserve short reads, peeks and transacted replies",()=>{
  const {call}=fixture();
  const spec={root:0,name:"\\??\\pipe\\msg",access:0xc0000000,message:true,readMessage:true};
  const server=call("pipeOpen",0,{...spec,create:true}).values[0];
  const client=call("pipeOpen",0,spec).values[0];
  assert.equal(call("pipeMode",client,{mode:2}).status,0);
  const receive={count:2,inline:new SharedArrayBuffer(2)};
  const exchange=call("pipeTransact",client,{bytes:Uint8Array.of(1,2,3),...receive});
  assert.equal(exchange.status,undefined);
  const s={count:2,inline:new SharedArrayBuffer(2)};
  assert.deepEqual(call("pipePeek",server,s).values,[2,3,1]);
  assert.equal(call("fileBeginRead",server,s).status,234);
  assert.deepEqual([...new Uint8Array(s.inline)],[1,2]);
  assert.deepEqual(call("fileBeginRead",server,s).values,[0,1,0,2]);
  assert.equal(new Uint8Array(s.inline)[0],3);
  assert.equal(call("fileWrite",server,{bytes:Uint8Array.of(4,2)}).status,0);
  assert.equal(exchange.status,0);
  assert.deepEqual([...new Uint8Array(receive.inline)],[4,2]);
  for (const bytes of [[],[5],[6,7]]) call("fileWrite",server,{bytes:Uint8Array.from(bytes)});
  assert.equal(call("fileBeginRead",client,receive).values[1],0);
  assert.equal(call("fileBeginRead",client,receive).values[1],1);
  assert.equal(call("fileBeginRead",client,receive).values[1],2);
  assert.deepEqual([...new Uint8Array(receive.inline)],[6,7]);
});

test("byte and message pipe quotas govern completion while the full write is readable",()=>{
  for (const message of [false,true]) for (const size of [0,2,5,6]) {
    const {call}=fixture();
    const spec={root:0,name:"\\??\\pipe\\quota",access:0xc0000000,message,readMessage:message};
    const server=call("pipeOpen",0,{...spec,create:true,inbound:64,outbound:size}).values[0];
    const client=call("pipeOpen",0,spec).values[0];
    const buffer=new SharedArrayBuffer(40);
    assert.equal(call("pipeLocal",server,{buffer}).status,0);
    const info=new Uint32Array(buffer);
    assert.equal(info[4],64);
    assert.equal(info[6],size);
    const pending=call("fileWrite",server,{bytes:Uint8Array.of(1,2,3,4,5,6)});
    const receive={count:2,inline:new SharedArrayBuffer(2)};
    for (let remaining=6;remaining;remaining-=2) {
      assert.equal(pending.status,remaining<=size ? 0 : undefined);
      assert.equal(call("pipePeek",client,receive).values[1],remaining);
      assert.equal(call("fileBeginRead",client,receive).values[1],2);
      assert.deepEqual([...new Uint8Array(receive.inline)],[7-remaining,8-remaining]);
    }
    assert.deepEqual(pending,{status:0,values:[6]});
  }
});

test("canceling partially read or queued writes drops their unread bytes and unblocks later writes",()=>{
  const {call}=fixture();
  const [reader,writer]=call("pipePair",0,{size:1}).values;
  const duplicate=call("pipeDuplicate",writer,{same:true}).values[0];
  const bytes=Uint8Array.of(1,2,3,4);
  const first=call("fileWrite",writer,{bytes});
  const second=call("fileWrite",duplicate,{bytes});
  const third=call("fileWrite",writer,{bytes});
  const receive={count:1,inline:new SharedArrayBuffer(1)};
  assert.equal(call("fileBeginRead",reader,receive).values[1],1);
  assert.equal(call("pipeCancel",writer).status,0);
  assert.equal(first.status,995);
  assert.equal(third.status,995);
  assert.equal(second.status,undefined);
  assert.equal(call("pipePeek",reader,receive).values[1],4);
  const inline=new SharedArrayBuffer(3);
  assert.equal(call("fileBeginRead",reader,{count:3,inline}).values[1],3);
  assert.deepEqual([...new Uint8Array(inline)],[1,2,3]);
  assert.deepEqual(second,{status:0,values:[4]});
  assert.equal(call("fileBeginRead",reader,receive).values[1],1);
  assert.equal(new Uint8Array(receive.inline)[0],4);
});

test("large overlapped reads scatter into guest spans without a duplicate staging buffer",()=>{
  const {call}=fixture();
  const count=16*1024*1024+1;
  const [reader,writer]=call("pipePair",0,{size:count}).values;
  const field=()=>new BigUint64Array(new SharedArrayBuffer(8));
  const pages=[new Uint8Array(new SharedArrayBuffer(count-1)),new Uint8Array(new SharedArrayBuffer(1))];
  const io={address:48n,event:0,status:field(),information:field(),pages};
  const read=call("fileBeginRead",reader,{io,count});
  const bytes=new Uint8Array(count);
  bytes[0]=42;bytes[count-1]=91;
  assert.equal(call("fileWrite",writer,{bytes}).status,0);
  assert.deepEqual(read,{status:0,values:[count]});
  assert.equal(io.information[0],BigInt(count));
  assert.equal(pages[0][0],42);
  assert.equal(pages[1][0],91);
});
