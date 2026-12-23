import { unhandledSyscall } from './guest-event.mjs';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

export function checkClipboardFormats(run,module,read) {
  const backend = new WebAssembly.Module(read('assets/process-server.wasm'));
  const guestServer=()=>new WebAssembly.Instance(backend,{transport:{keysChanged(){},wake(){}}}).exports;
  const gui=guestServer();
  const result=()=>new Uint32Array(gui.memory.buffer,gui.result(),4);
  const libraries=Object.fromEntries(['user32.dll','gdi32.dll','kernelbase.dll']
    .map(name=>[name,read('assets/'+name)]));
  const fake=read('tests/win32u.dll'), marked=Buffer.from(fake);
  assert.ok(fake.readUInt32LE(0x3c)>=0x51);
  Buffer.from('Wine builtin DLL\0').copy(marked,0x40);

  let reservedId, registerCalls=0;
  function launch(flavor,commandLine,win32u,pinnedNtdll) {
    assert.equal(gui.create(0),0);
    const [,,pid,tid]=result();
    const loaded={...libraries};
    if (win32u) loaded['win32u.dll']=win32u;
    try {
      return run(module,read('tests/clipboard-formats-'+flavor+'.exe'),()=>{},{
        libraries:loaded, commandLine,
        request(message) {
          switch (message.op) {
            case 'registerUserAtom': {
              ++registerCalls;
              const name=message.name;
              const buf=new Uint16Array(gui.memory.buffer,gui.userAtomNameBuffer(),name.length);
              for (let i=0;i<name.length;++i) buf[i]=name.charCodeAt(i);
              const status=gui.registerUserAtom(tid,name.length);
              const atom=result()[0];
              if (!status && name==='Shell IDList Array') {
                if (reservedId) assert.equal(atom,reservedId);
                reservedId=atom;
              }
              return {status,values:[atom]};
            }
            case 'getUserAtomName': {
              const status=gui.getUserAtomName(tid,message.format);
              if (status) return {status};
              const length=Math.min(result()[0],message.buffer.byteLength/2-1);
              const out=new Uint16Array(message.buffer);
              out.set(new Uint16Array(gui.memory.buffer,gui.userAtomNameBuffer(),length));
              out[length]=0;
              return {status:0,values:[length]};
            }
            case 'libraryOpen': {
              if (!pinnedNtdll || message.name!=='ntdll.dll') return {status:2};
              const path='C:\\ExecuteWineGui\\ntdll.dll';
              new Uint16Array(message.pathBuffer).set(Uint16Array.from(path,c=>c.charCodeAt(0)));
              return {status:0,values:[1,pinnedNtdll.length,path.length]};
            }
            case 'libraryRead':
              new Uint8Array(message.buffer).set(pinnedNtdll.subarray(message.offset,message.offset+message.count));
              return {status:0,values:[message.count]};
            case 'libraryClose': return {status:0};
            case 7: return {status:0,values:[message.timeout]}; // RPC_PROCESS_TERMINATE
            default: throw Error('Unexpected USER format request '+message.op);
          }
        },
      });
    } finally {
      gui.finishProcess(pid,0);
    }
  }

  // USER class names occupy the same atom namespace before a format has
  // registered. Removing the class owner must not retire the format.
  assert.equal(gui.create(0),0);
  const [,,classPid,classTid]=result();
  const sharedName='Shell IDList Array';
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),sharedName.length)
    .set(Array.from(sharedName,c=>c.charCodeAt(0)));
  const classAtom=gui.registerClass(classTid,sharedName.length,0x140001000n);
  assert.ok(classAtom>=0xc000);
  assert.equal(launch('compact'),42);
  assert.equal(reservedId,classAtom);
  gui.finishProcess(classPid,0);
  // The creating process has exited; the session can still look up its
  // original spelling before another process re-registers the name.
  assert.equal(launch('compact','@'+reservedId.toString(16)),42);
  assert.equal(launch('wine',undefined,marked),42);
  const fault = unhandledSyscall(module);
  assert.throws(()=>launch('wine',undefined,fake),fault);
  const before=registerCalls;
  assert.throws(()=>launch('wine','?',marked),fault);
  assert.equal(registerCalls,before);

  if (process.env.EXECUTE_PINNED_WIN32U_PE) {
    const win32u=readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE);
    const ntdll=readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE);
    assert.equal(launch('wine','@'+reservedId.toString(16),win32u,ntdll),42);
    assert.equal(launch('wine',undefined,win32u,ntdll),42);
  }
  const fresh=guestServer();
  assert.equal(fresh.create(0),0);
  const freshIds=new Uint32Array(fresh.memory.buffer,fresh.result(),4);
  const [,,freshPid,freshTid]=freshIds;
  assert.equal(fresh.getUserAtomName(freshTid,reservedId)>>>0,0xc0000008,'separate server has no shared names');
  fresh.finishProcess(freshPid,0);
  console.log('User32 and pinned Wine Win32u share case-insensitive registered format IDs with typed name round-trip and session lifetime');
}
