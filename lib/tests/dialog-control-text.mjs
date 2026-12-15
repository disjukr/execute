import assert from 'node:assert/strict';
import {runInNewContext} from 'node:vm';

function probeAddress(file) {
  const pe=file.readUInt32LE(0x3c), opt=pe+24;
  const first=opt+file.readUInt16LE(pe+20), count=file.readUInt16LE(pe+6);
  function offset(rva) {
    for (let i=0;i<count;i++) {
      const at=first+i*40, base=file.readUInt32LE(at+12), bytes=file.readUInt32LE(at+16);
      if (rva>=base && rva-base<bytes) return file.readUInt32LE(at+20)+rva-base;
    }
    assert.fail('No fixture section for export RVA '+rva);
  }
  const exp=offset(file.readUInt32LE(opt+112)), names=offset(file.readUInt32LE(exp+32));
  const functions=offset(file.readUInt32LE(exp+28)), ords=offset(file.readUInt32LE(exp+36));
  for (let i=0;i<file.readUInt32LE(exp+24);i++) {
    const name=offset(file.readUInt32LE(names+i*4));
    if (file.toString('ascii',name,file.indexOf(0,name))!=='DlgTextProbeProc') continue;
    const rva=file.readUInt32LE(functions+file.readUInt16LE(ords+i*2)*4);
    return file.readBigUInt64LE(opt+24)+BigInt(rva);
  }
  assert.fail('Dialog probe WndProc is missing from the real fixture');
}

export function checkDialogControlText(run,module,read) {
  const [terminate,createThread,createChild]=runInNewContext(
    read('assets/process-services.js').toString()+'\n[RPC_PROCESS_TERMINATE,RPC_THREAD_CREATE,GUI_CREATE_CHILD]');
  const image=read('tests/dialog-control-text.exe');
  const libraries=Object.fromEntries(['kernelbase.dll','user32.dll','gdi32.dll'].map(name=>[name,read('assets/'+name)]));
  const hwndProbe=probeAddress(image);

  for (const scoped of [false,true]) {
    const {exports:gui}=new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),{transport:{keysChanged(){},wake(){}}});
    const result=()=>Array.from(new Uint32Array(gui.memory.buffer,gui.result(),4));
    assert.equal(gui.create(0),0);
    const [,,pid,tid]=result();
    let foreignPid;
    let captionReads=0,captionWrites=0;
    const atoms=new Map();
    function register(thread,name,proc,ansi=false) {
      new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length).set(Uint16Array.from(name,c=>c.charCodeAt(0)));
      return gui.registerClass(thread,name.length,proc,ansi ? 1 : 0);
    }
    function otherDialog(thread,name) {
      const atom=register(thread,name,hwndProbe);
      assert.ok(atom,'Authentic Wine class with fixture PE WndProc');
      const parent=gui.openWindow(thread,24,24,0,atom,0x80000000,0,0,1,1);
      assert.ok(parent);
      assert.equal(gui.windowCommand(thread,parent,createChild,(atom|(183<<16))>>>0),1);
      assert.ok(result()[0]);
      return parent.toString(16);
    }
    let commandLine='';
    if (scoped) {
      assert.equal(gui.call(tid,createThread,0,0),0);
      const [,peer]=result();
      assert.equal(gui.create(0),0);
      let foreignTid;
      [,,foreignPid,foreignTid]=result();
      commandLine='X '+otherDialog(peer,'DlgText peer thread')+' '+otherDialog(foreignTid,'DlgText foreign process');
    }
    try {
      assert.equal(run(module,image,()=>{},{
        commandLine,libraries,pid,tid,
        request(q) {
          if (q.op===terminate) return {status:0,values:[q.timeout]};
          if (q.op==='libraryOpen') return {status:2};
          if (q.op==='systemMenu') {
            assert.equal(q.action,0,'this control has no attached system menu');
            return {status:0,values:[0,0]};
          }
          if (q.op==='windowProperty') {
            const name=new Uint16Array(gui.memory.buffer,gui.windowPropertyNameBuffer(),q.name.length);
            name.set(Uint16Array.from(q.name,c=>c.charCodeAt(0)));
            const status=gui.windowProperty(tid,q.hwnd,q.action,q.atom,name.length,q.value);
            return {status:status>>>0,values:result().slice(0,2)};
          }
          if (q.op==='getWindowSiblings') {
            const target=new Uint32Array(q.buffer);
            const status=gui.queryWindowSiblings(tid,q.hwnd,target.length,q.mode);
            const [required]=result();
            if (!status) target.set(new Uint32Array(gui.memory.buffer,gui.windowSiblingsBuffer(),required-1));
            return {status:status>>>0,values:[required]};
          }
          if (q.op==='setWindowCaption') {
            assert.ok(!scoped,'A denied send never writes a foreign/sibling-thread caption');
            captionWrites++;
            new Uint16Array(gui.memory.buffer,gui.windowCaptionBuffer(),q.title.length)
              .set(Uint16Array.from(q.title,c=>c.charCodeAt(0)));
            return {status:gui.setWindowCaption(tid,q.hwnd,q.title.length)>>>0};
          }
          if (q.op==='getWindowCaption') {
            assert.ok(!scoped,'The rejected control never consults the server caption');
            captionReads++;
            const target=new Uint16Array(q.buffer);
            const status=gui.getWindowCaption(tid,q.hwnd,target.length);
            const [n]=result();
            if (!status) target.set(new Uint16Array(gui.memory.buffer,gui.windowCaptionBuffer(),n+1));
            return {status:status>>>0,values:[n]};
          }
          assert.fail('Unexpected dialog control request: '+q.op);
        },
        surface:{
          registerClass(name,proc,ansi) {
            const atom=register(tid,name,proc,ansi);
            atoms.set(name,atom);
            return atom;
          },
          open(title,w,h,name,menu,style,exStyle,owner,x,y) {
            return gui.openWindow(tid,w,h,0,atoms.get(name),style,exStyle,owner,x,y);
          },
          call(hwnd,op,arg) {
            const ok=gui.windowCommand(tid,hwnd,op,arg);
            return {status:ok ? 0 : 1,values:result()};
          },
        },
      }),42);
      assert.deepEqual([captionReads,captionWrites],scoped ? [0,0] : [2,1],
        'Only intentional low-level decoy accesses consult the caption, not either dialog text API');
    } finally {
      if (foreignPid) gui.finishProcess(foreignPid,0);
      gui.finishProcess(pid,0);
    }
  }
  console.log('USER32 convenience and raw dialog text messages preserve real Unicode subclass callbacks, nested sends, and owner checks without using stored captions');
}
