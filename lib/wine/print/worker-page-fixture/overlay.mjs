import assert from 'node:assert/strict';

// Only used on temporary copied runtime files, never on shipped assets.
export function overlays({run,processWorker,serverWorker}) {
  const once=(source,anchor,replacement)=>{
    assert.equal(source.split(anchor).length,2,'Expected one exact fixture overlay anchor: '+anchor);
    return source.replace(anchor,replacement);
  };
  const gui='    guiRequest(hwnd,op,arg,reply) {';
  run=once(run,gui,gui+`
      if (op===0x50504731) {
        if (options.privatePrintPageFixture!==true || !options.request) return 120;
        if (hwnd || arg || !reply || !core.guestCanRead(reply,956n)) return 87;
        const fixed=[13,18,52,18,16];
        for (let i=0;i<fixed.length;i++)
          if (Number(core.gather(reply,BigInt(4*i),4))!==fixed[i]) return 87;
        const bgrx=new Uint8Array(936);
        for (let i=0;i<bgrx.length;) {
          const off=BigInt(20+i);
          const count=Math.min(bgrx.length-i,4096-Number((reply+off)%4096n));
          const ptr=core.guestSpan(reply,off,BigInt(count),1);
          bgrx.set(new Uint8Array(core.memory.buffer,Number(ptr),count),i);
          i+=count;
        }
        return options.request({op:'privatePrintPageFixture',bytes:bgrx}).status;
      }`);
  processWorker=once(processWorker,"message.op==='graphicsTestTransfer'",
    "message.op==='graphicsTestTransfer' || message.op==='privatePrintPageFixture'");
  const attach='    const testGraphicsTransfer =';
  serverWorker=once(serverWorker,attach,`
    let privatePrintContext=null;
    if (!parent && data.privatePrintFixture && isGraphicsProbeAmd64(file) &&
        libraries['gdi32.dll'] && !filesystemFirst.has('gdi32.dll')) {
      const binding=await import('./fixture-print-broker.mjs');
      privatePrintContext=await binding.admit(data.privatePrintFixture,file,libraries['gdi32.dll']);
    }
`+attach);
  const handler='        const q = msg.message;';
  serverWorker=once(serverWorker,handler,handler+`
        if (q.op==='privatePrintPageFixture') {
          if (!privatePrintContext || thread) return respond(caller,120);
          const alive=()=>endpoints.get(pid)===endpoint && endpoint.workers.get(tid)===worker &&
            server.liveThread(pid,tid);
          try {
            const result=await privatePrintContext.stage(caller,q.bytes,alive);
            if (alive()) {
              postMessage({kind:'privatePrintResult',...result});
              respond(caller,0);
            }
          } catch {if (alive()) respond(caller,87);}
          return;
        }`);
  const init='        thread, ...(testWineGdiMemory';
  serverWorker=once(serverWorker,init,'        thread, privatePrintPageFixture:!!privatePrintContext&&!thread, ...(testWineGdiMemory');
  return {run,processWorker,serverWorker};
}
