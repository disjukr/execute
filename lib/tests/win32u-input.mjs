import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

export function checkWin32uInput(run, module, read) {
  const [activate, recordFrame, cursorOp, terminate] = runInNewContext(read('assets/process-services.js').toString()+
    '\n([GUI_HOST_ACTIVATE,GUI_RECORD_WINDOW_FRAME,GUI_CURSOR_POSITION,RPC_PROCESS_TERMINATE])');
  const structural = read('tests/win32u.dll');
  const wineShape = Buffer.from(structural);
  Buffer.from('Wine builtin DLL\0').copy(wineShape,0x40);
  const image = read('tests/win32u-input-query.exe');
  const ntdllPath = 'C:\\ExecuteWineGui\\ntdll.dll';

  function launch(win32u, ntdll) {
    const gui = new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
      {transport:{keysChanged(){},wake(){}}}).exports;
    const values = () => Array.from(new Uint32Array(gui.memory.buffer,gui.result(),4));
    assert.equal(gui.create(0),0);
    const [,,pid,tid] = values();
    const name = 'Input queries';
    new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
      .set(Uint16Array.from(name,c=>c.charCodeAt(0)));
    const atom = gui.registerClass(tid,name.length,0x140001000n);
    assert.ok(atom);
    // Place client (6,7) at the guest fixture's (-18,57). A resizable
    // captioned frame at 96 DPI has 8px left and 31px top insets.
    const hwnd = gui.openWindow(tid,64,32,0,atom,0x10c40000,0,0,-18-6-8,57-7-31);
    assert.ok(hwnd);
    assert.equal(gui.windowCommand(tid,hwnd,recordFrame,0),1);
    assert.equal(gui.windowCommand(tid,hwnd,activate,0),1);
    assert.equal(gui.pointerInput(tid,hwnd,6,7,1),1);
    const position = values().slice(0,2);
    assert.deepEqual(position.map(x=>x|0),[-18,57]);
    assert.equal(gui.pointerInput(tid,0,99,99,1),0,'reject nonexistent guest surface');

    let reads = 0, pointerReads = 0;
    const sendKey = flags=>assert.equal(gui.keyboardInput(65,30,flags,hwnd,tid),1);
    const opts = {
      libraries:{'win32u.dll':win32u},
      request(message) {
        switch (message.op) {
          case 'getAsyncKeyboardState':
            assert.equal(message.key,65,'invalid guest keys never escape into the broker');
            switch (++reads) {
              case 2: sendKey(0); break;
              case 4: sendKey(2); break;
              case 5: sendKey(0); sendKey(2); break;
            }
            return {status:0,values:[gui.queryAsyncKey(tid,message.key)]};
          case 'libraryOpen':
            if (message.name!=='ntdll.dll' || !ntdll) return {status:2};
            new Uint16Array(message.pathBuffer).set(Uint16Array.from(ntdllPath,c=>c.charCodeAt(0)));
            return {status:0,values:[1,ntdll.length,ntdllPath.length]};
          case 'libraryRead':
            new Uint8Array(message.buffer).set(ntdll.subarray(message.offset,message.offset+message.count));
            return {status:0,values:[message.count]};
          case 'libraryClose': return {status:0};
          case terminate: return {status:0,values:[message.timeout]};
          default: throw Error('Unexpected Win32u input fixture request '+message.op);
        }
      },
      surface:{call(hwnd,op,arg) {
        assert.deepEqual([hwnd,op,arg],[0,cursorOp,0]);
        return ++pointerReads<=2 ? {status:0,values:position} : {status:0xc0000008,values:[]};
      }}
    };
    try {
      if (win32u===structural) {
        assert.throws(()=>run(module,image,()=>{},opts),/kwemu event 1\b/);
        assert.equal(reads,0);
        assert.equal(pointerReads,0);
      } else {
        assert.equal(run(module,image,()=>{},opts),42);
        assert.equal(reads,6);
        assert.equal(pointerReads,3);
      }
    } finally {
      gui.finishProcess(pid,0);
    }
  }

  launch(structural);
  launch(wineShape);
  if (process.env.EXECUTE_PINNED_WIN32U_PE) {
    assert.ok(process.env.EXECUTE_PINNED_NTDLL_PE);
    launch(readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE),readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE));
  }
  console.log('Wine Win32u reads and consumes guest async key state and returns guest-screen cursor coordinates');
}
