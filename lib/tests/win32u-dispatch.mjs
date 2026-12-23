import { unhandledSyscall } from './guest-event.mjs';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

export function checkWin32uDispatch(run, module, read) {
  const gui = new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
    {transport:{keysChanged(){},wake(){}}}).exports;
  const [query, release, service, beginDestroy, inDestroy] = runInNewContext(read('assets/process-services.js').toString()+
    '\n([GUI_IS_WINDOW,GUI_RELEASE_WINDOW,WINE_NTUSER_CALL_HWND_SERVICE,GUI_BEGIN_WINDOW_DESTROY,GUI_IS_WINDOW_IN_DESTROY])');
  const result = () => new Uint32Array(gui.memory.buffer,gui.result(),4);
  assert.equal(gui.create(0),0);
  const [,,pid,tid] = result();
  const name = 'IsWindow';
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length).set(Array.from(name,ch=>ch.charCodeAt(0)));
  const atom = gui.registerClass(tid,name.length,0x140001000n);
  assert.ok(atom);
  const destroyed = gui.openWindow(tid,16,16,0,atom,0x80000000,0,0,0,0);
  assert.ok(destroyed);
  assert.equal(gui.windowCommand(tid,destroyed,release,0),1);
  // Recreate a window in the same slot to ensure stale generation IDs fail.
  const live = gui.openWindow(tid,16,16,0,atom,0x80000000,0,0,0,0);
  assert.notEqual(live,destroyed);
  assert.equal(live&0xffff,destroyed&0xffff);
  assert.equal(gui.create(0),0);
  const [,,otherPid,otherTid] = result();
  const otherAtom = gui.registerClass(otherTid,name.length,0x140001000n);
  const foreign = gui.openWindow(otherTid,16,16,0,otherAtom,0x80000000,0,0,0,0);
  assert.ok(foreign && foreign!==live);
  assert.equal(gui.windowCommand(tid,foreign,beginDestroy,0),0,'only the owning thread marks destruction');
  assert.equal(gui.windowCommand(otherTid,foreign,beginDestroy,0),1);
  assert.equal(gui.windowCommand(otherTid,foreign,beginDestroy,0),0,'destruction begins once');

  const commandLine = [live,destroyed,foreign].map(hwnd=>hwnd.toString(16)).join(' ');
  const image = read('tests/win32u-window.exe');
  const native = read('tests/win32u.dll');
  assert.ok(native.readUInt32LE(0x3c)>=0x51);
  const wineShape = Buffer.from(native);
  // The real pinned Wine DLL has this DOS metadata. Add it to the small
  // structural fixture only, then require an unmarked image not to bind.
  Buffer.from('Wine builtin DLL\0').copy(wineShape,0x40);
  let calls = [];
  function launch(win32u, command=commandLine, request) {
    calls = [];
    return run(module,image,()=>{},{
      commandLine:command,
      request,
      libraries:{'win32u.dll':win32u},
      surface:{call(hwnd,op,arg) {
        calls.push([hwnd,op]);
        assert.ok(op===query || op===inDestroy);
        assert.equal(arg,0);
        return {status:gui.windowCommand(tid,hwnd,op,arg)?0:1,values:[0,0,0,0]};
      }},
    });
  }
  const expected = [[live,query],[foreign,query],[destroyed,query],
                    [live,inDestroy],[foreign,inDestroy],[destroyed,inDestroy]];
  const syscall = unhandledSyscall(module);
  assert.equal(launch(wineShape),42);
  assert.deepEqual(calls,expected);
  for (const command of ['!','?']) {
    assert.throws(()=>launch(wineShape,command),syscall);
    assert.deepEqual(calls,[]);
  }
  assert.throws(()=>launch(native),syscall);
  assert.deepEqual(calls,[]);
  assert.equal(launch(native,'@'),42);
  assert.deepEqual(calls,[]);
  assert.throws(()=>launch(wineShape,'@'),syscall);
  const wrongImmediate = Buffer.from(wineShape);
  const stub = Buffer.from([0x4c,0x8b,0xd1,0xb8,service&255,service>>8,0,0,0xf6,0x04,0x25]);
  const offset = wrongImmediate.indexOf(stub);
  assert.ok(offset>=0,'fixture syscall stub');
  wrongImmediate.writeUInt32LE(service+1,offset+4);
  assert.throws(()=>launch(wrongImmediate),syscall);
  assert.deepEqual(calls,[]);

  if (process.env.EXECUTE_PINNED_WIN32U_PE) {
    assert.ok(process.env.EXECUTE_PINNED_NTDLL_PE,'the real Win32u imports NTDLL exports not in the bundled facade');
    const ntdll = readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE);
    const path = 'C:\\ExecuteWineGui\\ntdll.dll';
    const terminateProcess = runInNewContext(read('assets/process-services.js').toString()+'\nRPC_PROCESS_TERMINATE');
    assert.equal(launch(readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE),commandLine, message => {
      switch (message.op) {
        case 'libraryOpen':
          if (message.name!=='ntdll.dll') return {status:2};
          new Uint16Array(message.pathBuffer).set(Uint16Array.from(path,ch=>ch.charCodeAt(0)));
          return {status:0,values:[1,ntdll.length,path.length]};
        case 'libraryRead':
          new Uint8Array(message.buffer).set(ntdll.subarray(message.offset,message.offset+message.count));
          return {status:0,values:[message.count]};
        case 'libraryClose': return {status:0};
        case terminateProcess: return {status:0,values:[message.timeout]};
        default: throw Error('Unexpected Wine Win32u fixture request '+message.op);
      }
    }),42);
    assert.deepEqual(calls,expected);
    console.log('Built Wine Win32u PE NtUserCallHwnd executed against Execute window registry');
  }
  gui.finishProcess(otherPid,0);
  gui.finishProcess(pid,0);
  console.log('Wine Win32u IsWindow dispatch distinguishes live, stale and foreign guest HWNDs and rejects unrelated syscalls');
}
