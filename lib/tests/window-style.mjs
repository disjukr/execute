import { unhandledSyscall } from './guest-event.mjs';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

export function checkWindowStyle(run, module, read) {
  const services = read('assets/process-services.js').toString();
  const [readStyle, prepare, write, terminate, createThread, readGeometry] = runInNewContext(services +
    '\n([GUI_READ_WINDOW_STYLE,GUI_PREPARE_WINDOW_EXSTYLE,GUI_WRITE_WINDOW_EXSTYLE,RPC_PROCESS_TERMINATE,RPC_THREAD_CREATE,GUI_READ_WINDOW_GEOMETRY])');
  const native = read('tests/win32u.dll');
  const wine = Buffer.from(native);
  assert.ok(native.readUInt32LE(0x3c)>=0x51);
  Buffer.from('Wine builtin DLL\0').copy(wine,0x40);

  function launch(flavor, win32u, request, commandLine) {
    const gui = new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
      {transport:{keysChanged(){},wake(){}}}).exports;
    const result=()=>Array.from(new Uint32Array(gui.memory.buffer,gui.result(),4));
    assert.equal(gui.create(0),0);
    const [,,pid,tid]=result();
    assert.equal(gui.call(tid,createThread,0,0),0);
    const [,sameProcessThread]=result();
    assert.equal(gui.create(0),0);
    const [,,foreignPid,foreignTid]=result();
    const libraries=Object.fromEntries(['gdi32.dll','user32.dll','kernelbase.dll'].map(name=>[name,read('assets/'+name)]));
    if (win32u) libraries['win32u.dll']=win32u;
    const drag=flavor==='drag';
    if (drag) libraries['shell32.dll']=read('assets/shell32.dll');
    const classAtoms=new Map(), systemMenus=new Map();
    const commands=[];
    try {
      const geometry=flavor.startsWith('geometry-');
      const fixture=drag?'shell-drag-accept.exe':geometry?'window-'+flavor+'.exe':'window-style-'+flavor+'.exe';
      const code=run(module,read('tests/'+fixture),()=>{},{
        libraries, commandLine,
        request:flavor!=='compact' && !geometry ? request : q=>{
          if (q.op==='getWindowCaption') {
            const target=new Uint16Array(q.buffer);
            const status=gui.getWindowCaption(tid,q.hwnd,target.length);
            if (status) return {status};
            const [length]=result();
            target.set(new Uint16Array(gui.memory.buffer,gui.windowCaptionBuffer(),length+1));
            return {status:0,values:[length]};
          }
          if (q.op==='getWindowClassName') {
            const status=gui.getWindowClassName(tid,q.hwnd);
            if (status) return {status};
            const target=new Uint16Array(q.buffer);
            const length=Math.min(target.length-1,result()[0]);
            target.set(new Uint16Array(gui.memory.buffer,gui.userAtomNameBuffer(),length));
            target[length]=0;
            return {status:0,values:[length]};
          }
          if (q.op==='windowProperty') {
            const name=new Uint16Array(gui.memory.buffer,gui.windowPropertyNameBuffer(),q.name.length);
            for (let i=0;i<name.length;i++) name[i]=q.name.charCodeAt(i);
            const status=gui.windowProperty(tid,q.hwnd,q.action,q.atom,name.length,q.value);
            return {status,values:result().slice(0,2)};
          }
          if (q.op==='systemMenu') {
            if (q.action===1) systemMenus.set(q.hwnd,q.handle);
            if (q.action===2) systemMenus.delete(q.hwnd);
            const h=systemMenus.get(q.hwnd) ?? 0n;
            return {status:0,values:[Number(h & 0xffffffffn),Number(h >> 32n)]};
          }
          if (request) return request(q);
          if (q.op==='libraryOpen') return {status:2};
          if (q.op===terminate) return {status:0,values:[q.timeout]};
          assert.equal(q.op,'windowUserData');
          const status=gui.windowUserData(tid,q.hwnd,q.action,q.candidate);
          return {status,values:result().slice(0,2)};
        },
        surface:{
          registerClass(name,proc) {
            new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
              .set(Array.from(name,c=>c.charCodeAt(0)));
            const atom=gui.registerClass(tid,name.length,proc);
            classAtoms.set(name,atom);
            return atom;
          },
          open(title,width,height,cls,menu,style,exStyle,owner,x,y,childId) {
            const atom=typeof cls==='number' ? cls : classAtoms.get(cls);
            const hwnd=childId===null ? gui.openWindow(tid,width,height,0,atom,style,exStyle,owner,x,y) :
              gui.openChildWindow(tid,owner,width,height,0,atom,style,exStyle,childId,x,y);
            if (!hwnd && childId!==null) return {error:result()[0]};
            assert.ok(hwnd);
            if (title) {
              new Uint16Array(gui.memory.buffer,gui.windowCaptionBuffer(),title.length)
                .set(Uint16Array.from(title,c=>c.charCodeAt(0)));
              assert.equal(gui.setWindowCaption(tid,hwnd,title.length),0);
            }
            if (geometry) assert.equal(gui.windowCommand(tid,hwnd,readGeometry,0),0,'unrecorded frame is not queryable');
            // A rejected request must not carry the previous caller's HWND
            // data (notably the owner WndProc) through the shared mailbox.
            assert.equal(gui.windowCommand(tid,hwnd,prepare,-20),1);
            assert.ok(result()[2] || result()[3]);
            assert.equal(gui.windowCommand(foreignTid,hwnd,prepare,-20),1);
            assert.deepEqual(result(),[5,0,0,0]);
            assert.equal(gui.windowCommand(foreignTid,hwnd,readStyle,-20),1);
            assert.deepEqual(result(),[0,exStyle,0,0]);
            assert.equal(gui.windowCommand(foreignTid,hwnd,write,0x10),1);
            assert.deepEqual(result(),[5,0,0,0]);
            assert.equal(gui.windowCommand(sameProcessThread,hwnd,write,0x10),1);
            assert.deepEqual(result(),[120,0,0,0]);
            assert.equal(gui.windowCommand(tid,hwnd,readStyle,-20),1);
            assert.deepEqual(result().slice(0,2),[0,exStyle]);
            return hwnd;
          },
          positionWindow(hwnd,action,position) {
            const ok=gui.windowPosition(tid,hwnd,action,...position);
            return {status:ok?0:1,values:result()};
          },
          call(hwnd,op,arg) {
            if (op===write) commands.push(arg);
            const ok=gui.windowCommand(tid,hwnd,op,arg);
            return {status:ok?0:1,values:result()};
          },
        },
      });
      assert.equal(code,42);
      assert.deepEqual(commands,drag?[0x98,0x98,0x88,0x88]:geometry?[]:[0x10,0,0x18,0,0x10]);
    } finally {
      gui.finishProcess(foreignPid,0);
      gui.finishProcess(pid,0);
    }
  }
  launch('compact');
  launch('drag');
  console.log('Wine Shell32 DragAcceptFiles toggles a live guest HWND style, honors callbacks, and leaves stale HWNDs alone');
  launch('wine',wine);
  launch('geometry-compact');
  launch('geometry-wine',wine);
  assert.throws(()=>launch('wine',native),unhandledSyscall(module));
  assert.throws(()=>launch('wine',wine,undefined,'!'),unhandledSyscall(module));
  assert.throws(()=>launch('wine',wine,undefined,'?'),unhandledSyscall(module));

  if (process.env.EXECUTE_PINNED_WIN32U_PE) {
    const ntdll = readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE);
    const path='C:\\ExecuteWineGui\\ntdll.dll';
    const winePe=readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE);
    const request=message=>{
      switch (message.op) {
        case 'libraryOpen':
          if (message.name!=='ntdll.dll') return {status:2};
          new Uint16Array(message.pathBuffer).set(Uint16Array.from(path,ch=>ch.charCodeAt(0)));
          return {status:0,values:[1,ntdll.length,path.length]};
        case 'libraryRead':
          new Uint8Array(message.buffer).set(ntdll.subarray(message.offset,message.offset+message.count));
          return {status:0,values:[message.count]};
        case 'libraryClose': return {status:0};
        case terminate: return {status:0,values:[message.timeout]};
        default: throw Error('Unexpected Wine style fixture request '+message.op);
      }
    };
    launch('wine',winePe,request);
    launch('geometry-wine',winePe,request);
  }
  console.log('USER32 and pinned Wine Win32u query real guest frame/client size and translate differing coordinates');
  console.log('AMD64 USER32 and pinned Wine Win32u share real HWND extended styles and deliver guest WM_STYLECHANGING/CHANGED');
}
