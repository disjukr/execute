import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";

// Run one browser worker with synchronous broker replies. A cache hit may
// avoid the preflight round trip, never the transfer that checks the draw.
export async function checkDrawPreflight(read) {
  const generation=new Int32Array(new SharedArrayBuffer(4));
  const mailbox=new Int32Array(new SharedArrayBuffer(512));
  let requests=0,status=0,send;
  const start=runInNewContext(read("assets/process-worker.js")+"\nonmessage",{
    performance, importScripts(){}, close(){}, RPC_PROCESS_TERMINATE:57,
    ProcessExecution:class { release(){} acquire(){} },
    runExecutable(module,file,output,options) { send=options.request; return 0; },
    postMessage({kind}) {
      if (kind!=="request") return;
      requests++;
      mailbox[1]=status;
      Atomics.store(mailbox,0,1);
    },
  });
  await start({data:{mailbox:mailbox.buffer,windowGeneration:generation.buffer}});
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
  status=0xc0000008;
  assert.equal(transfer(23).status,status);
  assert.equal(check().status,status);
  status=0;
  assert.equal(check().status,0);
  Atomics.add(generation,0,1);
  status=0xc0000008;
  assert.equal(check().status,status);
}
