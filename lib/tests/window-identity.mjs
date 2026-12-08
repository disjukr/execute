import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

export function checkWindowIdentity(run, module, read) {
  const gui = new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
    {transport:{wake(){}}}).exports;
  const [createChild,release,queryThread,queryRelation,terminate,queryDpi,recordFrame,readGeometry] = runInNewContext(
    read('assets/process-services.js').toString()+
    '\n([GUI_CREATE_CHILD,GUI_RELEASE_WINDOW,GUI_QUERY_WINDOW_THREAD,GUI_QUERY_WINDOW_RELATION,RPC_PROCESS_TERMINATE,GUI_QUERY_WINDOW_DPI,GUI_RECORD_WINDOW_FRAME,GUI_READ_WINDOW_GEOMETRY])');
  const result=()=>Array.from(new Uint32Array(gui.memory.buffer,gui.result(),4));
  assert.equal(gui.create(0),0);
  const [,,pid,tid]=result();
  assert.equal(gui.create(0),0);
  const [,,foreignPid,foreignTid]=result();

  const name='QueryWindow';
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
    .set(Array.from(name,c=>c.charCodeAt(0)));
  const atom=gui.registerClass(tid,name.length,0x140001000n);
  const foreignName='qUERYwINDOW';
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),foreignName.length)
    .set(Array.from(foreignName,c=>c.charCodeAt(0)));
  const foreignAtom=gui.registerClass(foreignTid,foreignName.length,0x140001000n);
  assert.ok(atom);
  assert.equal(atom,foreignAtom,'class atom comparisons ignore case');
  const open=(thread,style,owner)=>gui.openWindow(thread,16,16,0,thread===tid?atom:foreignAtom,style,0,owner,0,0);
  const stale=open(tid,0x80000000,0);
  assert.ok(stale);
  assert.equal(gui.windowCommand(tid,stale,release,0),1);
  // WS_VISIBLE remains set on minimized windows. An invisible parent, by
  // contrast, makes a visible child invisible per IsWindowVisible.
  const owner=open(tid,0xb0000000,0);
  assert.notEqual(owner,stale);
  assert.equal(owner&0xffff,stale&0xffff);
  const popup=open(tid,0x90000000,owner);
  const disabled=open(tid,0x98000000,owner);
  const hidden=open(tid,0x80000000,owner);
  function childOf(hwnd) {
    assert.equal(gui.windowCommand(tid,hwnd,createChild,atom),1);
    const [child]=result();
    assert.ok(child);
    return child;
  }
  const child=childOf(owner), sibling=childOf(owner), hiddenChild=childOf(hidden);
  const foreign=open(foreignTid,0x90000000,0);
  assert.ok(owner && popup && disabled && hidden && foreign);
  for (const [thread,hwnd] of [[tid,owner],[foreignTid,foreign]]) {
    assert.equal(gui.windowCommand(thread,hwnd,recordFrame,0),1);
    assert.equal(gui.windowCommand(tid,hwnd,queryDpi,0),1);
    assert.deepEqual(result(),[96,0x6010,0,0]);
  }
  assert.equal(gui.windowCommand(foreignTid,owner,queryThread,0),1);
  assert.deepEqual(result(),[0,tid,pid,0]);
  assert.equal(gui.windowCommand(foreignTid,stale,queryThread,0),1);
  assert.deepEqual(result(),[1400,0,0,0]);
  assert.equal(gui.windowCommand(foreignTid,owner,queryRelation,0),1);
  assert.equal(result()[2],0,'relation queries do not leave prior thread data');

  const commandLine='#'+[owner,popup,disabled,hidden,child,sibling,hiddenChild,foreign,stale,pid,tid,foreignPid,foreignTid]
    .map(n=>n.toString(16)).join(' ');
  const defaultLibraries=Object.fromEntries(['user32.dll','gdi32.dll','kernelbase.dll']
    .map(name=>[name,read('assets/'+name)]));
  const fake=read('tests/win32u.dll'), marked=Buffer.from(fake);
  Buffer.from('Wine builtin DLL\0').copy(marked,0x40);

  function launch(flavor, win32u, command=commandLine, request) {
    const libraries={...defaultLibraries};
    if (win32u) libraries['win32u.dll']=win32u;
    return run(module,read('tests/window-identity-'+flavor+'.exe'),()=>{},{
      commandLine:command, libraries,
      request(message) {
        if (message.op==='getWindowClassName') {
          const status=gui.getWindowClassName(tid,message.hwnd);
          if (status) return {status};
          const target=new Uint16Array(message.buffer);
          const length=Math.min(target.length-1,result()[0]);
          target.set(new Uint16Array(gui.memory.buffer,gui.userAtomNameBuffer(),length));
          target[length]=0;
          return {status:0,values:[length]};
        }
        if (request) return request(message);
        if (message.op==='libraryOpen') return {status:2};
        if (message.op===terminate) return {status:0,values:[message.timeout]};
        throw Error('Unexpected class identity request '+message.op);
      },
      surface:{call(hwnd,op,arg) {
        assert.ok([queryThread,queryRelation,queryDpi,readGeometry].includes(op));
        const ok=gui.windowCommand(tid,hwnd,op,arg);
        return {status:ok?0:1,values:result()};
      }},
    });
  }
  assert.equal(launch('compact'),42);
  assert.equal(launch('wine',marked),42);
  assert.throws(()=>launch('wine',fake),/kwemu event 1\b/);
  assert.equal(launch('wine',marked,'%'),42);
  assert.throws(()=>launch('wine',fake,'%'),/kwemu event 1\b/);
  for (const cmd of ['!','?','&']) assert.throws(()=>launch('wine',marked,cmd),/kwemu event 1\b/);

  if (process.env.EXECUTE_PINNED_WIN32U_PE) {
    const ntdll=readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE),path='C:\\ExecuteWineGui\\ntdll.dll';
    assert.equal(launch('wine',readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE),commandLine,message=>{
      switch (message.op) {
        case 'libraryOpen':
          if (message.name!=='ntdll.dll') return {status:2};
          new Uint16Array(message.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
          return {status:0,values:[1,ntdll.length,path.length]};
        case 'libraryRead':
          new Uint8Array(message.buffer).set(ntdll.subarray(message.offset,message.offset+message.count));
          return {status:0,values:[message.count]};
        case 'libraryClose': return {status:0};
        case terminate: return {status:0,values:[message.timeout]};
        default: throw Error('Unexpected Wine HWND identity fixture request '+message.op);
      }
    }),42);
  }
  gui.finishProcess(foreignPid,0);
  gui.finishProcess(pid,0);
  console.log('AMD64 USER32 and pinned Wine PE query real guest HWND thread/process ownership, hierarchy, Z-order, visibility, real DPI and process-specific class names');
}
