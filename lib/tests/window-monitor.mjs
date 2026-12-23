import { unhandledSyscall } from './guest-event.mjs';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

export function checkWindowMonitor(run,module,read) {
  const terminate=runInNewContext(read('assets/process-services.js').toString()+'\nRPC_PROCESS_TERMINATE');
  const unmarked=read('tests/win32u.dll');
  const marked=Buffer.from(unmarked);
  Buffer.from('Wine builtin DLL\0').copy(marked,0x40);
  const pinned=process.env.EXECUTE_PINNED_WIN32U_PE && readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE);
  const ntdll=pinned && readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE);
  const ntdllPath='C:\\ExecuteWineGui\\ntdll.dll';
  function check(flavor,win32u,commandLine='') {
    const screenSize=new BigInt64Array(new SharedArrayBuffer(16));
    Atomics.store(screenSize,0,commandLine==='N' ? 640n : 640n|(480n<<32n));
    Atomics.store(screenSize,1,17n);
    const libraries=Object.fromEntries(['kernelbase.dll','user32.dll','gdi32.dll'].map(name=>[name,read('assets/'+name)]));
    if (win32u) libraries['win32u.dll']=win32u;
    return run(module,read(`tests/window-monitor-${flavor}.exe`),()=>{},{
      libraries,screenSize,commandLine,
      request(q) {
        if (q.op===terminate) return {status:0,values:[q.timeout]};
        if (q.op==='libraryOpen') {
          if (!pinned || win32u!==pinned || q.name!=='ntdll.dll') return {status:2};
          new Uint16Array(q.pathBuffer).set(Uint16Array.from(ntdllPath,c=>c.charCodeAt(0)));
          return {status:0,values:[1,ntdll.length,ntdllPath.length]};
        }
        if (q.op==='libraryRead') {
          new Uint8Array(q.buffer).set(ntdll.subarray(q.offset,q.offset+q.count));
          return {status:0,values:[q.count]};
        }
        if (q.op==='libraryClose') return {status:0};
        assert.fail('Unexpected monitor RPC: '+q.op);
      },
    });
  }
  assert.equal(check('compact'),42);
  assert.equal(check('compact',undefined,'N'),42);
  assert.equal(check('wine',marked),42);
  assert.throws(()=>check('wine',unmarked),unhandledSyscall(module));
  if (pinned) assert.equal(check('wine',pinned),42);
  console.log('AMD64 USER32 and pinned Wine monitor selectors use live guest area, exact edges, and typed Win32 monitor info');
}
