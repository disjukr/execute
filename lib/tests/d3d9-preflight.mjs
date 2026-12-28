import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";

// Run one browser worker with synchronous broker replies. A cache hit may
// avoid the preflight round trip, never the transfer that checks the draw.
export async function checkDrawPreflight(read) {
  const generation=new Int32Array(new SharedArrayBuffer(4));
  const mailbox=new Int32Array(new SharedArrayBuffer(512));
  const drawSlot=new SharedArrayBuffer(12+1904),draws=[];
  let requests=0,status=0,send,drawBytes,trace,waits;
  const start=runInNewContext(read("assets/process-worker.js")+"\nonmessage",{
    performance, importScripts(){}, close(){}, RPC_PROCESS_TERMINATE:57,
    ProcessExecution:class { release(){} acquire(){} },
    runExecutable(module,file,output,options) {
      ({request:send,drawBytes}=options);
      trace=options.jit.traceCpu;
      return 0;
    },
    postMessage(data) {
      if (data.hostWaits) waits=data.hostWaits;
      if (data==="d3d9Draw") {
        const [resource,hwnd,size]=new Uint32Array(drawSlot,0,3);
        draws.push([resource,hwnd,size,new Uint8Array(drawSlot,12,size).at(-1)]);
      } else if (data.kind!=="request") return;
      requests++;
      mailbox[1]=status;
      mailbox[2]=data==="d3d9Draw"?251:0;
      Atomics.store(mailbox,0,1);
    },
  });
  const drawTarget=new Int32Array(new SharedArrayBuffer(4));
  await start({data:{drawSlot,drawTarget,tracePulmu:true,mailbox:mailbox.buffer,windowGeneration:generation.buffer}});
  const target={hwnd:0x10024,resource:1,legacy9:true};
  const check=(extra={})=>send({...target,op:"graphicsTestCheckTarget",legacyCommand:23,length:1904,...extra});
  const transfer=command=>send({...target,op:"graphicsTestTransfer",command});
  assert.equal(check().status,0);
  check({length:1808});
  assert.equal(requests,1);
  for (const other of [{legacyCommand:21},{legacy9:false},{resource:2},{hwnd:0x20024}]) {
    const before=requests;
    check(other);
    assert.equal(requests,before+1);
    check();
  }
  for (const command of [23,1,7,6]) {
    const before=requests;
    transfer(command);
    check();
    assert.equal(requests,before+(command===23?1:2));
  }
  // Reuse the same slot for two sizes. The header specifies the live
  // range and the next broker error invalidates the preflight as usual.
  const draw=n=>send({...target,op:"graphicsTestTransfer",command:23,bytes:drawBytes.subarray(0,n)});
  drawBytes[1903]=19;
  assert.equal(draw(1904).status,0);
  drawBytes[1807]=18;
  status=0xc0000008;
  assert.equal(draw(1808).status,status);
  assert.deepEqual(draws,[[1,0x10024,1904,19],[1,0x10024,1808,18]]);
  assert.equal(check().status,status);
  assert.equal(transfer(23).status,status);
  assert.equal(check().status,status);
  status=0;
  assert.equal(check().status,0);
  Atomics.add(generation,0,1);
  status=0xc0000008;
  assert.equal(check().status,status);

  // A shared D3D11 preflight never authorizes a copy source, a different
  // destination, a D3D9 packet or an actual transfer. Deletion clears it.
  const draw11={op:"graphicsTestCheckTarget",resource:1,command:31};
  const before=requests;
  Atomics.store(drawTarget,0,1);
  assert.equal(send(draw11).status,0);
  assert.equal(requests,before);
  assert.equal(send({...draw11,copySource:2}).status,status);
  assert.equal(send({...draw11,resource:2}).status,status);
  assert.equal(check().status,status);
  assert.equal(send({...draw11,op:"graphicsTestTransfer"}).status,status);
  Atomics.store(drawTarget,0,0);
  assert.equal(send(draw11).status,status);
  assert.equal(send({...draw11,resource:0}).status,status);
  assert.equal(requests,before+6);
  trace({entries:[]});
  const costs=waits.find(r=>r.operation==="broker/graphicsTestTransfer");
  const timed=costs.commands.find(r=>r.command===23);
  assert.equal(timed.serviceCalls,2);
  assert.equal(timed.serviceMs,0.5);
  assert.equal(timed.calls,4);
  assert.equal(costs.calls,costs.commands.reduce((n,r)=>n+r.calls,0)+1); // one D3D11 packet
  await checkDrawBurst(read);
}

// Exercise the limit, timeout races, and a non-draw interrupt without
// depending on worker scheduling or the host timer resolution.
async function checkDrawBurst(read) {
  const create=runInNewContext(read("assets/server-worker.js")+"\ncreateDrawBurst",{});
  let delivered=0,time=0,action;
  const signal=create((word,index,expected,limit)=>{
    assert.equal(word,signal.word);
    assert.equal(index,0);
    assert.equal(expected,1);
    assert(limit>0 && limit<=0.25);
    action();
    return "timed-out";
  },()=>time);
  const claim=()=>Atomics.compareExchange(signal.word,0,1,2)===1;
  assert(!claim());
  await signal.run(()=>assert(!claim()));
  Atomics.store(signal.word,1,1);
  action=()=>assert(claim());
  await signal.run(()=>{ ++delivered; });
  assert.equal(delivered,8);
  assert(!claim());
  action=()=>{ time+=3; assert(claim()); };
  await signal.run(()=>{ ++delivered; });
  assert.equal(delivered,10);
  assert(!claim());
  action=()=>{};
  await signal.run(()=>{ ++delivered; });
  assert.equal(delivered,11);
  assert(!claim());
  // The next producer can claim the slot before the current reply
  // returns control to the broker.
  await signal.run(()=>{
    if (++delivered===12) assert(claim());
    else Atomics.store(signal.word,0,0);
  });
  assert.equal(delivered,13);
  assert(!claim());

  const mailbox=new Int32Array(new SharedArrayBuffer(284)),drawSlot=new SharedArrayBuffer(12+1904);
  const calls=[],word=new Int32Array(new SharedArrayBuffer(8));
  const reply=how=>{
    const header=new Uint32Array(drawSlot,0,3);
    calls.push([how,...header]);
    mailbox[1]=calls.length===2 ? 0xc0000008 : 0;
    Atomics.store(mailbox,0,1);
  };
  const sync=Object.create(Atomics);
  sync.notify=(field,index,count)=>{
    if (field!==word) return Atomics.notify(field,index,count);
    if (Atomics.load(word,0)===0) return 0;
    assert.equal(Atomics.exchange(word,0,0),2);
    reply("notify");
    return 1;
  };
  let guest,waits;
  const start=runInNewContext(read("assets/process-worker.js")+"\nonmessage",{
    Atomics:sync,performance,importScripts(){},close(){},RPC_PROCESS_TERMINATE:57,
    ProcessExecution:class {release(){} acquire(){}},
    runExecutable(_,file,out,options){guest=options;return 0;},
    postMessage(data) {
      if(data==="d3d9Draw") reply("message");
      else if(data.hostWaits) waits=data.hostWaits;
    },
  });
  await start({data:{drawSlot,tracePulmu:true,drawSignal:word,mailbox:mailbox.buffer,windowGeneration:new SharedArrayBuffer(4)}});
  const draw=n=>guest.request({op:"graphicsTestTransfer",legacy9:true,command:23,
    resource:3,hwnd:7,bytes:guest.drawBytes.subarray(0,n)}).status;
  assert.equal(draw(1808),0);
  Atomics.store(word,0,1);
  assert.equal(draw(1904),0xc0000008);
  Atomics.store(word,0,1);
  guest.registerThread({});
  assert.equal(Atomics.load(word,0),0);
  assert.equal(draw(1904),0);
  Atomics.store(word,0,1);
  assert.equal(draw(1808),0);
  assert.equal(draw(1808),0);
  guest.jit.traceCpu({entries:[]});
  assert.equal(waits[0].commands[0].calls,5);
  assert.equal(waits[0].commands[0].signals,2);
  assert.deepEqual(calls,[
    ["message",3,7,1808],["notify",3,7,1904],["message",3,7,1904],
    ["notify",3,7,1808],["message",3,7,1808],
  ]);
}
