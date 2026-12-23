import { unhandledSyscall } from './guest-event.mjs';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';

function focusProbeAddress(file) {
  const pe=file.readUInt32LE(0x3c), opt=pe+24;
  const first=opt+file.readUInt16LE(pe+20), count=file.readUInt16LE(pe+6);
  function offset(rva) {
    for (let i=0;i<count;i++) {
      const at=first+i*40, base=file.readUInt32LE(at+12), bytes=file.readUInt32LE(at+16);
      if (rva>=base && rva-base<bytes) return file.readUInt32LE(at+20)+rva-base;
    }
    throw Error(`Unmapped fixture RVA ${rva}`);
  }
  const exp=offset(file.readUInt32LE(opt+112)), names=offset(file.readUInt32LE(exp+32));
  const functions=offset(file.readUInt32LE(exp+28)), ords=offset(file.readUInt32LE(exp+36));
  for (let i=0;i<file.readUInt32LE(exp+24);i++) {
    const name=offset(file.readUInt32LE(names+i*4));
    if (file.toString('ascii',name,file.indexOf(0,name))!=='FocusProbeProc') continue;
    const rva=file.readUInt32LE(functions+file.readUInt16LE(ords+i*2)*4);
    return file.readBigUInt64LE(opt+24)+BigInt(rva);
  }
  throw Error('Guest focus fixture WndProc export missing');
}

export function checkWindowIdentity(run, module, read) {
  const gui = new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
    {transport:{keysChanged(){},wake(){}}}).exports;
  const [createChild,release,queryThread,queryRelation,terminate,queryDpi,recordFrame,readGeometry,activate,getFocus,queryInput,queryActive,queryFocus,queryForeground,readCaption,queryIsWindow,queryLastPopup,setOwner,queryRootOwner,hostActivate,hostDeactivate,focusUpdate,focusCommit,readWindowStyle,isChild,writeWindowStyle,setStyle,postNull,getWndProc,setActive] = runInNewContext(
    read('assets/process-services.js').toString()+
    '\n([GUI_CREATE_CHILD,GUI_RELEASE_WINDOW,GUI_QUERY_WINDOW_THREAD,GUI_QUERY_WINDOW_RELATION,RPC_PROCESS_TERMINATE,GUI_QUERY_WINDOW_DPI,GUI_RECORD_WINDOW_FRAME,GUI_READ_WINDOW_GEOMETRY,GUI_ACTIVATE,GUI_GET_FOCUS,GUI_QUERY_INPUT_WINDOW,WINDOW_INPUT_ACTIVE,WINDOW_INPUT_FOCUS,WINDOW_INPUT_FOREGROUND,GUI_READ_WINDOW_CAPTION,GUI_IS_WINDOW,WINDOW_QUERY_LAST_ACTIVE_POPUP,GUI_SET_OWNER,WINDOW_QUERY_ANCESTOR_ROOT_OWNER,GUI_HOST_ACTIVATE,GUI_HOST_DEACTIVATE,GUI_CHANGE_FOCUS,FOCUS_COMMIT,GUI_READ_WINDOW_STYLE,GUI_IS_CHILD_WINDOW,GUI_WRITE_WINDOW_EXSTYLE,GUI_WINDOW_STYLE,GUI_POST_NULL,GUI_GET_WNDPROC,GUI_SET_ACTIVE_WINDOW])');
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
  function childOf(hwnd,classAtom=atom,id=0,thread=tid) {
    assert.equal(gui.windowCommand(thread,hwnd,createChild,(classAtom|(id<<16))>>>0),1);
    const [child]=result();
    assert.ok(child);
    return child;
  }
  const child=childOf(owner), sibling=childOf(owner), hiddenChild=childOf(hidden);
  const nested=childOf(child), popupChild=childOf(popup);
  const foreignOwner=open(foreignTid,0x90000000,0);
  const foreign=open(foreignTid,0x90000000,foreignOwner);
  assert.ok(owner && popup && disabled && hidden && foreignOwner && foreign);
  const caption='Foreign é 中';
  new Uint16Array(gui.memory.buffer,gui.windowCaptionBuffer(),caption.length)
    .set(Array.from(caption,c=>c.charCodeAt(0)));
  assert.equal(gui.setWindowCaption(tid,foreign,caption.length) >>> 0,0xc0000022);
  assert.equal(gui.setWindowCaption(foreignTid,foreign,caption.length),0);
  assert.equal(gui.setWindowCaption(tid,stale,caption.length) >>> 0,0xc0000008);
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

  const commandLine='#'+[owner,popup,disabled,hidden,child,sibling,hiddenChild,foreign,stale,nested,popupChild,foreignOwner,pid,tid,foreignPid,foreignTid]
    .map(n=>n.toString(16)).join(' ');
  const defaultLibraries=Object.fromEntries(['user32.dll','gdi32.dll','kernelbase.dll']
    .map(name=>[name,read('assets/'+name)]));
  const fake=read('tests/win32u.dll'), marked=Buffer.from(fake);
  Buffer.from('Wine builtin DLL\0').copy(marked,0x40);

  assert.equal(gui.windowCommand(tid,0,queryInput,queryForeground),1);
  assert.deepEqual(result(),[0,0,0,0],'no foreground window until a guest activates');
  assert.equal(gui.windowCommand(tid,owner,activate,0),0,'a minimized owner cannot take input');
  assert.equal(gui.windowCommand(tid,owner,setStyle,0),1);
  assert.equal(result()[0],0xb0000000,'a minimized window retains WS_VISIBLE');
  assert.equal(gui.windowCommand(tid,owner,setStyle,0x90000000),1);
  assert.equal(gui.windowCommand(tid,owner,activate,0),1);
  assert.equal(gui.windowCommand(foreignTid,foreign,activate,0),1);
  assert.equal(gui.windowCommand(foreignTid,0,queryInput,queryActive),1);
  assert.deepEqual(result(),[foreign,0,0,0]);
  assert.equal(gui.windowCommand(tid,0,queryInput,queryFocus),1);
  assert.deepEqual(result(),[owner,0,0,0]);
  assert.equal(gui.windowCommand(tid,owner,queryInput,queryForeground),0,'queries do not accept an input HWND');
  assert.equal(gui.windowCommand(tid,0,queryInput,3),0,'unknown input query is rejected');

  let testKeyboardThread=tid;
  function launch(flavor, win32u, command=commandLine, request) {
    const libraries={...defaultLibraries};
    if (win32u) libraries['win32u.dll']=win32u;
    return run(module,read('tests/window-identity-'+flavor+'.exe'),()=>{},{
      commandLine:command, libraries,
      request(message) {
        if (message.op==='threadDpiContext')
          return {status:0,values:[gui.threadDpiContext(tid,message.context)]};
        if (message.op==='getWindowSiblings') {
          const target=new Uint32Array(message.buffer);
          const status=gui.queryWindowSiblings(tid,message.hwnd,target.length,message.mode) >>> 0;
          const [required]=result();
          if (!status) target.set(new Uint32Array(gui.memory.buffer,gui.windowSiblingsBuffer(),required-1));
          return {status,values:[required]};
        }
        if (message.op==='getKeyboardState') {
          if (message.key!==undefined)
            return {status:0,values:[gui.queryQueueKey(testKeyboardThread,message.key)]};
          const ptr=gui.readKeyboardSnapshot(testKeyboardThread);
          const target=new Uint8Array(message.buffer);
          if (ptr) {
            const source=new Uint8Array(gui.memory.buffer,ptr,target.length);
            for (let i=0;i<target.length;i++) target[i]=source[i]&0x81;
          }
          return {status:0};
        }
        if (message.op==='getGuiThreadInfo') {
          const status=gui.queryGuiThreadInfo(tid,message.threadId) >>> 0;
          const out=new Uint32Array(message.buffer);
          if (!status) out.set(new Uint32Array(gui.memory.buffer,gui.guiThreadInfoBuffer(),out.length));
          return {status};
        }
        if (message.op==='setWindowCaption') {
          new Uint16Array(gui.memory.buffer,gui.windowCaptionBuffer(),message.title.length)
            .set(Array.from(message.title,c=>c.charCodeAt(0)));
          return {status:gui.setWindowCaption(tid,message.hwnd,message.title.length) >>> 0};
        }
        if (message.op==='getWindowCaption') {
          const target=new Uint16Array(message.buffer);
          const status=gui.getWindowCaption(tid,message.hwnd,target.length);
          if (status) return {status};
          const [length]=result();
          target.set(new Uint16Array(gui.memory.buffer,gui.windowCaptionBuffer(),length+1));
          return {status:0,values:[length]};
        }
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
        assert.ok([queryThread,queryRelation,queryDpi,readGeometry,getFocus,queryInput,readCaption,queryIsWindow,focusUpdate,readWindowStyle,isChild,getWndProc,setActive].includes(op),`unexpected GUI request ${op}`);
        const ok=gui.windowCommand(tid,hwnd,op,arg);
        return {status:ok?0:1,values:result()};
      }},
    });
  }
  assert.equal(launch('compact'),42);
  assert.equal(launch('wine',marked),42);
  assert.throws(()=>launch('wine',fake),unhandledSyscall(module));
  assert.equal(launch('wine',marked,'%'),42);
  assert.throws(()=>launch('wine',fake,'%'),unhandledSyscall(module));
  for (const cmd of ['!','?','&','^','@','+','=','_','$','|','[','Q']) assert.throws(()=>launch('wine',marked,cmd),unhandledSyscall(module));

  let launchPinned;
  if (process.env.EXECUTE_PINNED_WIN32U_PE) {
    const ntdll=readFileSync(process.env.EXECUTE_PINNED_NTDLL_PE),path='C:\\ExecuteWineGui\\ntdll.dll';
    const win32u=readFileSync(process.env.EXECUTE_PINNED_WIN32U_PE);
    launchPinned=command=>launch('wine',win32u,command,message=>{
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
    });
    assert.equal(launchPinned(commandLine),42);
  }
  const dialog=open(tid,0x90000000,0);
  const leafParent=open(tid,0x90000000,0);
  const otherDialog=open(foreignTid,0x90000000,0);
  const otherChild=childOf(otherDialog,foreignAtom,301,foreignTid);
  const duplicateControl=childOf(dialog,atom,47);
  childOf(dialog,atom,47);
  const controlHigh=childOf(dialog,atom,65535), nest=childOf(dialog,atom,9);
  const controlNested=childOf(nest,atom,513), controlZero=childOf(dialog,atom,0);
  for (let i=0;i<130;i++) childOf(dialog,atom,1000+i);
  const noKids=childOf(leafParent,atom,8);
  const controls='I'+[dialog,duplicateControl,controlZero,controlHigh,controlNested,nest,duplicateControl,
    stale,otherDialog,otherChild,noKids,136].map(h=>h.toString(16)).join(' ');
  assert.equal(launch('compact',undefined,controls),42);
  assert.equal(launch('wine',marked,controls),42);
  if (launchPinned) assert.equal(launchPinned(controls),42);
  assert.equal(gui.windowCommand(tid,dialog,release,0),1);
  assert.equal(gui.windowCommand(tid,leafParent,release,0),1);
  assert.equal(gui.windowCommand(foreignTid,otherDialog,release,0),1);
  console.log("Compact and pinned Wine query real guest dialog IDs and ordered sibling snapshots");
  const enumerationParent=open(tid,0x80000000,0);
  const enumerationPopup=open(foreignTid,0x80000000,enumerationParent);
  const olderEnumerationChild=childOf(enumerationParent);
  const enumerationBranch=childOf(enumerationParent);
  const enumerationLeaf=childOf(enumerationBranch);
  const enumerationCommand='N'+[enumerationParent,enumerationPopup,enumerationBranch,enumerationLeaf,
    olderEnumerationChild,stale].map(h=>h.toString(16)).join(' ');
  assert.equal(launch('wine',marked,enumerationCommand),42);
  if (launchPinned) assert.equal(launchPinned(enumerationCommand),42);
  assert.equal(gui.windowCommand(foreignTid,enumerationPopup,release,0),1);
  assert.equal(gui.windowCommand(tid,enumerationParent,release,0),1);
  console.log("Exact Wine window list returns real current-desktop Z-order and recursive HWND snapshots");
  const tabDialog=open(tid,0x90000000,0);
  const tabShadow=open(foreignTid,0x90000000,tabDialog);
  const tabChild=(parent,style,exstyle=0)=>{
    const hwnd=childOf(parent);
    assert.equal(gui.windowCommand(tid,hwnd,setStyle,style|0x40000000),1);
    if (exstyle) assert.equal(gui.windowCommand(tid,hwnd,writeWindowStyle,exstyle),1);
    return hwnd;
  };
  const tabFirst=tabChild(tabDialog,0x10010000);
  const tabOpaque=tabChild(tabDialog,0x10000000);
  tabChild(tabOpaque,0x10010000);
  const tabBranch=tabChild(tabDialog,0x10000000,0x10000); // WS_EX_CONTROLPARENT
  const tabA=tabChild(tabBranch,0x10010000), tabB=tabChild(tabBranch,0x10010000);
  tabChild(tabDialog,0x10000000);
  tabChild(tabDialog,0x00010000);
  tabChild(tabDialog,0x18010000);
  const tabLast=tabChild(tabDialog,0x10010000);
  const tabs='T'+[tabDialog,tabFirst,tabBranch,tabA,tabB,tabLast,tabShadow,stale].map(h=>h.toString(16)).join(' ');
  assert.equal(launch('compact',undefined,tabs),42);
  assert.equal(launch('wine',marked,tabs),42);
  if (launchPinned) assert.equal(launchPinned(tabs),42);
  assert.equal(gui.windowCommand(foreignTid,tabShadow,release,0),1);
  assert.equal(gui.windowCommand(tid,tabDialog,release,0),1);
  console.log("Wine dialog tab order traverses real visible/enabled guest controls and normalizes typed HWNDs");
  const ansiName="QueryWindowAnsi";
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),ansiName.length)
    .set(Array.from(ansiName,c=>c.charCodeAt(0)));
  const ansiAtom=gui.registerClass(foreignTid,ansiName.length,0x140001000n,1);
  assert.ok(ansiAtom);
  const ordinary=open(tid,0x80000000,0), iconic=open(tid,0xa0000000,0), zoomed=open(tid,0x81000000,0);
  const ansiWindow=gui.openWindow(foreignTid,16,16,0,ansiAtom,0x80000000,0,0,0,0);
  assert.ok(ordinary && iconic && zoomed && ansiWindow);
  const windowState='W'+[ordinary,ansiWindow,iconic,zoomed,stale].map(h=>h.toString(16)).join(' ');
  assert.equal(launch('compact',undefined,windowState),42);
  assert.equal(launch('wine',marked,windowState),42);
  if (launchPinned) assert.equal(launchPinned(windowState),42);
  for (const hwnd of [ordinary,iconic,zoomed]) assert.equal(gui.windowCommand(tid,hwnd,release,0),1);
  assert.equal(gui.windowCommand(foreignTid,ansiWindow,release,0),1);

  // A non-pumping but empty guest queue is not hung. The original Wine
  // threshold requires both pending input and more than five seconds.
  assert.equal(gui.create(0),0);
  const [,,,hangTid]=result();
  const hungName="QueryWindowHang";
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),hungName.length)
    .set(Array.from(hungName,c=>c.charCodeAt(0)));
  const hungAtom=gui.registerClass(hangTid,hungName.length,0x140001000n);
  const hungWindow=gui.openWindow(hangTid,16,16,0,hungAtom,0x80000000,0,0,0,0);
  assert.ok(hungAtom && hungWindow);
  function queueClock(ticks) { gui.pollTimeouts(116444736000000000n+ticks,ticks); }
  function checkHung(hung) {
    const cmd='H'+hungWindow.toString(16)+' '+(hung ? '1' : '0');
    assert.equal(launch('compact',undefined,cmd),42);
    assert.equal(launch('wine',marked,cmd),42);
    if (launchPinned) assert.equal(launchPinned(cmd),42);
  }
  queueClock(100n);
  assert.equal(gui.peekMessage(hangTid,1),0);
  queueClock(100000100n);
  checkHung(false); // no signaled Wine queue
  assert.equal(gui.peekMessage(hangTid,1),0);
  assert.equal(gui.windowCommand(hangTid,hungWindow,postNull,0),1);
  checkHung(false);
  queueClock(150000100n);
  checkHung(false); // strict threshold
  queueClock(150000101n);
  checkHung(true);
  assert.equal(gui.peekMessage(hangTid,1),1); // removes real posted message, refreshes access
  const [posted,postedTarget]=result();
  assert.equal(posted,0);
  assert.equal(postedTarget,hungWindow);
  checkHung(false);
  queueClock(200000102n);
  checkHung(false);
  assert.equal(gui.windowCommand(hangTid,hungWindow,release,0),1);
  console.log("USER32/pinned Wine report actual ANSI, minimized/maximized and signaled-stale queue state");
  function focusProbe(flavor, execute) {
    const label='FocusProbe-'+flavor, file=read('tests/window-identity-'+flavor+'.exe');
    new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),label.length)
      .set(Array.from(label,c=>c.charCodeAt(0)));
    const probeClass=gui.registerClass(tid,label.length,focusProbeAddress(file));
    assert.ok(probeClass);
    const root=gui.openWindow(tid,16,16,0,probeClass,0x90000000,0,0,0,0);
    const a=childOf(root,probeClass), b=childOf(root,probeClass), c=childOf(root,probeClass);
    const disabledChild=childOf(disabled,probeClass);
    const inactive=gui.openWindow(tid,16,16,0,probeClass,0x80000000,0,0,0,0);
    for (const hwnd of [root,inactive]) assert.equal(gui.windowCommand(tid,hwnd,recordFrame,0),1);
    assert.equal(gui.windowCommand(tid,root,activate,0),1);
    const cmd='F'+[root,a,b,c,inactive,stale,foreign,disabledChild].map(h=>h.toString(16)).join(' ');
    assert.equal(execute(cmd),42);
    assert.equal(gui.windowCommand(tid,inactive,release,0),1);
    assert.equal(gui.windowCommand(tid,disabledChild,release,0),1);
    assert.equal(gui.windowCommand(tid,root,release,0),1);
  }
  focusProbe('compact',cmd=>launch('compact',undefined,cmd));
  focusProbe('wine',launchPinned ?? (cmd=>launch('wine',marked,cmd)));
  assert.equal(gui.windowCommand(tid,owner,activate,0),1);
  assert.equal(gui.windowCommand(foreignTid,foreign,activate,0),1);
  console.log("Guest SetFocus activates hidden roots and honors WndProc reentrancy on real child HWNDs");
  function keyState(thread,key,down,toggle=0) {
    testKeyboardThread=thread;
    const cmd='K'+[key,down,toggle].map(n=>n.toString(16)).join(' ');
    assert.equal(launch('compact',undefined,cmd),42);
    assert.equal(launch('wine',marked,cmd),42);
    if (launchPinned && thread===tid && (key===65 || key===20)) assert.equal(launchPinned(cmd),42);
  }
  function removeKey(thread,msg,hwnd,key) {
    for (let n=0;n<32 && gui.nextMessage(thread);n++) {
      const r=result();
      if (r[0]===msg && r[1]===hwnd && r[2]===key) return;
    }
    assert.fail(`No queued guest key ${msg.toString(16)} ${key} for HWND ${hwnd}`);
  }
  assert.equal(gui.keyboardInput(66,48,0,foreign,foreignTid),1);
  keyState(foreignTid,66,0); // pending, not removed
  assert.equal(gui.windowCommand(tid,owner,hostActivate,0),1);
  assert.equal(gui.keyboardInput(67,46,0,foreign,foreignTid),0,'late foreign-surface event rejected');
  assert.equal(gui.committedTextInput(foreignTid,foreign,0xd55c),0,'old IME target rejected');
  assert.equal(gui.committedTextInput(foreignTid,owner,0xd55c),0,'wrong IME thread rejected');
  for (const ch of [0,3,13,0x7f,0xd800,0xdfff,0x110000])
    assert.equal(gui.committedTextInput(tid,owner,ch),0,'invalid IME character');
  assert.equal(gui.compositionTarget(foreignTid,foreign),0,"reject stale preedit on old surface");
  assert.equal(gui.compositionTarget(foreignTid,owner),0,"reject preedit from another thread");
  assert.equal(gui.compositionTarget(tid,owner),1);
  assert.deepEqual(result().slice(0,2),[owner,tid]);
  assert.equal(gui.committedTextInput(tid,owner,0xd55c),1);
  assert.equal(gui.committedTextInput(tid,owner,0x1f600),1);
  removeKey(tid,0x286,owner,0xd55c);
  for (const ch of [0xd83d,0xde00]) {
    assert.ok(gui.nextMessage(tid));
    assert.deepEqual(result(),[0x286,owner,ch,1]);
  }
  const ctrlC = withCtrl => {
    if (withCtrl) assert.equal(gui.keyboardInput(17,29,0,owner,tid),1);
    assert.equal(gui.keyboardInput(67,46,0,owner,tid,3),1);
    assert.equal(gui.keyboardInput(67,46,2,owner,tid),1);
    if (withCtrl) assert.equal(gui.keyboardInput(17,29,2,owner,tid),1);
    removeKey(tid,0x100,owner,67);
    const message=new Uint32Array(gui.memory.buffer,gui.result(),7);
    const translate=[tid,owner,67,message[3],message[6]];
    assert.equal(gui.translateHostText(...translate),Number(withCtrl));
    assert.equal(gui.translateHostText(...translate),0,'each keydown translates at most once');
    if (withCtrl) removeKey(tid,0x102,owner,3);
    removeKey(tid,0x101,owner,67);
    if (withCtrl) removeKey(tid,0x101,owner,0xa2); // The Wine queue resolves VK_LCONTROL.
  };
  ctrlC(false);
  ctrlC(true);
  const queueStatus=runInNewContext(read('assets/process-services.js').toString()+'\nGUI_QUERY_MESSAGE_QUEUE');
  const inputState=()=>{
    assert.equal(gui.windowCommand(tid,0,queueStatus,0),1);
    return result()[1];
  };
  assert.equal(inputState(),0);
  assert.equal(gui.keyboardInput(49,2,0,owner,tid,49),1);
  assert.equal(inputState(),1,'GetInputState includes a pending key');
  assert.equal(inputState(),1);
  assert.equal(gui.windowCommand(tid,0,queueStatus,1),1);
  assert.equal(result()[0],0x10001,'reading input state preserves the changed key bit');
  removeKey(tid,0x100,owner,49);
  const keyMessage=new Uint32Array(gui.memory.buffer,gui.result(),7);
  const pendingKey=[tid,owner,49,keyMessage[3],keyMessage[6]];
  assert.equal(inputState(),0);
  // Drain a registered message, as a nested pre-translation hook can do.
  assert.equal(gui.postWindowMessage(tid,owner,0xc001,0,0),1);
  assert.equal(gui.peekGuestMessage(tid,owner,0xc001,0xc001,1),1);
  assert.equal(gui.peekGuestMessage(tid,owner,0xc001,0xc001,1),0);
  assert.equal(gui.translateHostText(...pendingKey),1);
  assert.equal(gui.translateHostText(...pendingKey),0);
  removeKey(tid,0x102,owner,49);
  assert.equal(gui.keyboardInput(49,2,2,owner,tid),1);
  removeKey(tid,0x101,owner,49);
  assert.equal(gui.pointerMotion(tid,owner,2,2),1);
  assert.equal(inputState(),0,'mouse motion alone is not GetInputState input');
  for (const down of [1,0]) {
    assert.equal(gui.pointerInput(tid,owner,2,2,down),1);
    assert.equal(inputState(),4,'GetInputState includes pending mouse buttons');
    for (let n=0;n<16 && inputState();n++) assert.ok(gui.nextMessage(tid));
    assert.equal(inputState(),0);
  }
  assert.equal(gui.keyboardInput(65,30,0,owner,tid),1);
  keyState(tid,65,0);
  removeKey(tid,0x100,owner,65);
  keyState(tid,65,1);
  keyState(foreignTid,65,0); // foreign pending key keeps its own queue snapshot
  keyState(tid,67,0);
  removeKey(foreignTid,0x100,foreign,66);
  keyState(foreignTid,66,1);
  removeKey(foreignTid,0x101,foreign,66); // actual Wine release during host hand-off
  keyState(foreignTid,66,0);
  assert.equal(gui.windowCommand(tid,owner,hostDeactivate,0),1);
  // Wine may drop a now-unroutable message once no HWND has focus, but
  // draining still updates the old queue; it never targets the new app.
  for (let n=0;n<32 && gui.nextMessage(tid);n++) {}
  keyState(tid,65,0);
  assert.equal(gui.keyboardInput(65,30,0,owner,tid),0,'detached surface has no guest input');
  assert.equal(gui.committedTextInput(tid,owner,0xd55c),0,'detached surface has no IME input');
  const ephemeral=open(tid,0x90000000,0);
  assert.equal(gui.windowCommand(tid,ephemeral,activate,0),1);
  assert.equal(gui.keyboardInput(20,58,0,ephemeral,tid),1);
  removeKey(tid,0x100,ephemeral,20);
  keyState(tid,20,1,1);
  assert.equal(gui.windowCommand(tid,0,focusUpdate,focusCommit),1);
  assert.equal(gui.windowCommand(tid,ephemeral,release,0),1);
  keyState(tid,20,0,1); // destruction unpresses, does not clear the toggle
  assert.equal(gui.keyboardInput(20,58,2,ephemeral,tid),0,'torn-down HWND cannot route input');
  console.log("Compact and pinned Wine guest keyboard state tracks dequeued input, foreign focus hand-off, disconnect and toggles");
  assert.equal(gui.windowCommand(tid,owner,activate,0),1);
  assert.equal(gui.windowCommand(foreignTid,foreign,activate,0),1);
  assert.equal(gui.windowCommand(foreignTid,foreign,release,0),1);
  assert.equal(gui.windowCommand(tid,foreignOwner,queryRelation,queryLastPopup),1);
  assert.deepEqual(result(),[0,foreignOwner,0,0],'stale last active popup falls back to the owning guest HWND');
  assert.equal(gui.windowCommand(tid,0,queryInput,queryForeground),1);
  assert.deepEqual(result(),[0,0,0,0],'closing the foreground window clears its active HWND');
  assert.equal(gui.windowCommand(tid,0,queryInput,queryActive),1);
  assert.deepEqual(result(),[owner,0,0,0],'closing another queue’s foreground leaves caller active');
  // Wine's owner setter checks owner-edge cycles. A cycle alternating
  // a popup owner edge with a physical child-parent edge must not hang the
  // root-owner traversal even when the graph was built through raw opcodes.
  assert.equal(gui.windowCommand(tid,popup,setOwner,popupChild),1);
  assert.equal(gui.windowCommand(tid,popup,queryRelation,queryRootOwner),1);
  assert.deepEqual(result(),[87,0,0,0]);
  assert.equal(gui.windowCommand(tid,popup,setOwner,owner),1);
  assert.equal(gui.windowCommand(tid,owner,release,0),1);
  assert.equal(launch('compact',undefined,'~'),42);
  assert.equal(launch('wine',marked,'~'),42);
  gui.finishProcess(foreignPid,0);
  gui.finishProcess(pid,0);
  console.log('AMD64 USER32 and pinned Wine PE query real guest HWND thread/process ownership, hierarchy, Z-order, visibility, DPI, class names, and separate foreground and thread input HWNDs, guest window captions, actual desktop ancestry, active popup history and a typed guest GUI queue snapshot');
}
