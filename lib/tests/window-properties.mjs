import { unhandledSyscall } from './guest-event.mjs';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

export function checkWindowProperties(run,module,read) {
  const [terminate,createThread,get,set] = runInNewContext(read('assets/process-services.js').toString()+
    '\n[RPC_PROCESS_TERMINATE,RPC_THREAD_CREATE,WINDOW_PROPERTY_GET,WINDOW_PROPERTY_SET]');
  const stub=read('tests/win32u.dll');
  const marked=Buffer.from(stub);
  Buffer.from('Wine builtin DLL\0').copy(marked,0x40);
  const pinned=process.env.EXECUTE_PINNED_WIN32U_PE && readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE);
  const ntdll=pinned && readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE);
  function check(flavor,win32u) {
    const {exports:gui}=new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),{transport:{keysChanged(){},wake(){}}});
    const result=()=>Array.from(new Uint32Array(gui.memory.buffer,gui.result(),4));
    assert.equal(gui.create(0),0);
    const [,,pid,tid]=result();
    assert.equal(gui.call(tid,createThread,0,0),0);
    const [,peer]=result();
    assert.equal(gui.create(0),0);
    const [,,foreignPid,foreignTid]=result();
    const libraries=Object.fromEntries(['kernelbase.dll','user32.dll','gdi32.dll'].map(dll=>[dll,read('assets/'+dll)]));
    if (win32u) libraries['win32u.dll']=win32u;
    let atom, checked=false;
    const path='C:\\ExecuteWineGui\\ntdll.dll';
    try {
      const code=run(module,read(`tests/window-properties-${flavor}.exe`),()=>{},{
        libraries,
        request(q) {
          if (q.op===terminate) return {status:0,values:[q.timeout]};
          if (q.op==='libraryOpen') {
            if (!pinned || win32u!==pinned || q.name!=='ntdll.dll') return {status:2};
            new Uint16Array(q.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
            return {status:0,values:[1,ntdll.length,path.length]};
          }
          if (q.op==='libraryRead') {
            new Uint8Array(q.buffer).set(ntdll.subarray(q.offset,q.offset+q.count));
            return {status:0,values:[q.count]};
          }
          if (q.op==='libraryClose') return {status:0};
          if (q.op==='systemMenu') {
            assert.equal(q.action,0,'destruction checks for a previously attached system menu');
            return {status:0,values:[0,0]};
          }
          assert.equal(q.op,'windowProperty');
          const name=new Uint16Array(gui.memory.buffer,gui.windowPropertyNameBuffer(),q.name.length);
          for (let i=0;i<name.length;i++) name[i]=q.name.charCodeAt(i);
          const status=gui.windowProperty(tid,q.hwnd,q.action,q.atom,name.length,q.value);
          const out=result().slice(0,2);
          if (!checked && q.value===0xfedc012389abcdefn) {
            checked=true;
            assert.equal(status,0);
            assert.equal(gui.windowProperty(peer,q.hwnd,get,0,name.length,0n),0);
            assert.deepEqual(result().slice(0,2),[0x89abcdef,0xfedc0123]);
            // First string atom in the fresh global table; this is not
            // the separate class/clipboard table.
            assert.equal(gui.windowProperty(peer,q.hwnd,get,0xc001,0,0n),0);
            assert.deepEqual(result().slice(0,2),[0x89abcdef,0xfedc0123]);
            assert.equal(gui.windowProperty(foreignTid,q.hwnd,get,0,name.length,0n)>>>0,0xc0000022);
            assert.deepEqual(result().slice(0,2),[0,0]);
            assert.equal(gui.windowProperty(tid,q.hwnd,0xff,0,name.length,0n)>>>0,0xc000000d);
            assert.equal(gui.windowProperty(tid,q.hwnd,get,0,256,0n)>>>0,0xc000000d);
          }
          return {status:status>>>0,values:out};
        },
        surface:{
          registerClass(name,proc) {
            new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length).set(Uint16Array.from(name,c=>c.charCodeAt(0)));
            atom=gui.registerClass(tid,name.length,proc);
            return atom;
          },
          open(title,w,h,cls,menu,style,exStyle,owner,x,y) {
            return gui.openWindow(tid,w,h,0,atom,style,exStyle,owner,x,y);
          },
          call(hwnd,op,arg) {
            const ok=gui.windowCommand(tid,hwnd,op,arg);
            return {status:ok ? 0 : 1,values:result()};
          },
        },
      });
      assert.equal(code,42);
      assert.ok(checked);
      const after=gui.openWindow(tid,24,24,0,atom,0x80000000,0,0,1,1);
      assert.ok(after);
      assert.equal(gui.windowProperty(tid,after,set,0xc001,0,1n)>>>0,0xc000000d,
        'destroying the last owning window releases the named atom');
    } finally {
      gui.finishProcess(foreignPid,0);
      gui.finishProcess(pid,0);
    }
  }
  check('compact');
  check('wine',marked);
  assert.throws(()=>check('wine',stub),unhandledSyscall(module));
  if (pinned) check('wine',pinned);
  console.log('Guest USER32 properties preserve Unicode keys and 64-bit cookies across same-process threads only; destruction releases values');
}
