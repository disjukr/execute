import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";

// Run one browser worker with synchronous broker replies. A cache hit may
// avoid the preflight round trip, never the transfer that checks the draw.
export async function checkDrawPreflight(read) {
  const generation=new Int32Array(new SharedArrayBuffer(4));
  const mailbox=new Int32Array(new SharedArrayBuffer(512));
  const drawSlot=new SharedArrayBuffer(12+1904),draws=[];
  let requests=0,status=0,send,drawBytes;
  const start=runInNewContext(read("assets/process-worker.js")+"\nonmessage",{
    performance, importScripts(){}, close(){}, RPC_PROCESS_TERMINATE:57,
    ProcessExecution:class { release(){} acquire(){} },
    runExecutable(module,file,output,options) {
      ({request:send,drawBytes}=options);
      return 0;
    },
    postMessage(data) {
      if (data==="d3d9Draw") {
        const [resource,hwnd,size]=new Uint32Array(drawSlot,0,3);
        draws.push([resource,hwnd,size,new Uint8Array(drawSlot,12,size).at(-1)]);
      } else if (data.kind!=="request") return;
      requests++;
      mailbox[1]=status;
      Atomics.store(mailbox,0,1);
    },
  });
  await start({data:{drawSlot,mailbox:mailbox.buffer,windowGeneration:generation.buffer}});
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
}
