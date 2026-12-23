import { unhandledSyscall } from './guest-event.mjs';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { runInNewContext } from 'node:vm';

export function checkWin32uInput(run, module, read) {
  checkQueuedInput(read);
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
        assert.throws(()=>run(module,image,()=>{},opts),unhandledSyscall(module));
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

export function checkQueuedInput(read) {
  const [activate,frame,capture,edit,focus,commit] = runInNewContext(read("assets/process-services.js").toString()+
    "\n[GUI_ACTIVATE,GUI_RECORD_WINDOW_FRAME,GUI_POINTER_CAPTURE,GUEST_TSF_MESSAGE,GUI_CHANGE_FOCUS,FOCUS_COMMIT]");
  const gui = new WebAssembly.Instance(new WebAssembly.Module(read("assets/process-server.wasm")),
    {transport:{keysChanged(){},wake(){}}}).exports;
  const result = () => new Int32Array(gui.memory.buffer,gui.result(),9);
  assert.equal(gui.create(0),0);
  const [,,pid,tid] = result();
  const name = "Queued input";
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
    .set(Uint16Array.from(name,c=>c.charCodeAt(0)));
  const atom = gui.registerClass(tid,name.length,0x140001000n);
  const parent = gui.openWindow(tid,800,600,0,atom,0x90000000,0,0,-17,26);
  assert.ok(parent);
  assert.equal(gui.windowCommand(tid,parent,frame,0),1);
  const child = gui.openChildWindow(tid,parent,720,480,0,atom,0x50000000,0,1n,13,87);
  assert.ok(child);
  assert.equal(gui.windowCommand(tid,child,frame,0),1);
  assert.equal(gui.windowCommand(tid,parent,activate,0),1);
  // Text from the host IME must follow a preceding keystroke, including
  // the WM_CHAR posted by TranslateMessage, and precede subsequent input.
  function next(id,wp,flags=1,first=0x100,last=0xffffffff) {
    assert.equal(gui.peekGuestMessage(tid,parent,first,last,flags),1);
    const [message,hwnd,key,lp,,,time] = result();
    assert.deepEqual([message,hwnd,key],[id,parent,wp]);
    return [lp,time];
  }
  assert.equal(gui.compositionInput(tid,child,42,2),0,'no edit for an unfocused child');
  for (const tsf of [false,true]) {
    assert.equal(gui.keyboardInput(8,14,0,parent,tid,8),1);
    assert.equal(gui.keyboardInput(8,14,2,parent,tid),1);
    const id=tsf ? edit : 0x286;
    const wp=tsf ? 0x10 : 0xd55c;
    if (tsf) assert.equal(gui.compositionInput(tid,parent,wp,2),1);
    else assert.equal(gui.committedTextInput(tid,parent,wp),1);
    assert.equal(gui.keyboardInput(65,30,0,parent,tid),1);
    assert.equal(gui.keyboardInput(65,30,2,parent,tid),1);
    assert.equal(gui.postWindowMessage(tid,parent,0xc001,42,0),1);
    next(0xc001,42); // ordinary posted messages retain their priority
    const [lp,time]=next(0x100,8);
    assert.equal(gui.translateHostText(tid,parent,8,lp,time),1);
    next(0x102,8);
    next(0x101,8);
    assert.equal(gui.peekGuestMessage(tid,child,id,id,0),0);
    assert.equal(next(id,wp,0,id,id)[0],tsf ? 2 : 1);
    assert.equal(next(id,wp)[0],tsf ? 2 : 1);
    next(0x100,65);
    next(0x101,65);
  }
  // A pending edit belongs to its original document. Even an empty edit
  // must preserve all bits of its ID for the receiving thread's TSF hook.
  assert.equal(gui.compositionInput(tid,parent,0x10001,0),1);
  assert.equal(gui.windowCommand(tid,child,focus,commit),1);
  assert.equal(gui.compositionTarget(tid,parent),1);
  assert.equal(result()[0],child);
  assert.equal(gui.peekGuestMessage(tid,child,edit,edit,0),0);
  assert.equal(next(edit,0x10001,1|(1<<16),edit,edit)[0],0); // PM_REMOVE | (QS_KEY << 16)
  assert.equal(gui.windowCommand(tid,parent,focus,commit),1);

  function grab(hwnd) {
    assert.equal(gui.windowCommand(tid,hwnd,capture,0),1);
    assert.equal(result()[0],0);
  }
  function mouse(id,kind,hwnd,local,screen,remove=1) {
    assert.equal(gui.peekGuestMessage(tid,0,id,id,remove),kind);
    const [message,target,,lp,,,,x,y] = result();
    assert.deepEqual([message,target],[id,hwnd]);
    assert.deepEqual([x,y],screen,"MSG.pt preserves the original screen point");
    assert.deepEqual([lp<<16>>16,lp>>16],local,"lParam belongs to the recipient at dequeue");
  }
  // Both events arrive while the guest is busy. Its down handler captures
  // the parent before Wine chooses a recipient for the pending release.
  assert.equal(gui.pointerInput(tid,child,373,355,1),1);
  assert.equal(gui.pointerInput(tid,child,373,355,0),1);
  mouse(0x201,3,child,[373,355],[369,468]);
  mouse(0x202,3,child,[373,355],[369,468],0);
  grab(parent);
  mouse(0x202,6,parent,[386,442],[369,468],0);
  mouse(0x202,6,parent,[386,442],[369,468]);
  grab(0);

  // Negative coordinates are valid during capture. A wheel lParam stays
  // in screen coordinates even when its destination changes in the queue.
  assert.equal(gui.pointerInput(tid,parent,4,15,1),1);
  assert.equal(gui.pointerWheel(tid,parent,4,15,0,120),1);
  grab(child);
  mouse(0x201,6,child,[-9,-72],[-13,41]);
  mouse(0x20a,6,child,[-13,41],[-13,41]);
  assert.equal(gui.pointerInput(tid,parent,4,15,0),1);
  mouse(0x202,6,child,[-9,-72],[-13,41]);
  grab(0);
  gui.finishProcess(pid,0);
}
