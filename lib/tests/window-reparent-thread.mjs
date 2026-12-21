import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {runInNewContext} from 'node:vm';

const build=process.argv[2];
assert(build,'Usage: node lib/tests/window-reparent-thread.mjs RUNTIME_BUILD');
const asset=name=>readFileSync(join(build,'assets',name));
const gui=new WebAssembly.Instance(new WebAssembly.Module(asset('process-server.wasm')),
  {transport:{keysChanged(){},wake(){}}}).exports;
const operations=runInNewContext(asset('process-services.js').toString()+
  '\n({RPC_THREAD_CREATE,GUI_RECORD_WINDOW_FRAME,GUI_WINDOW_STYLE,GUI_PREPARE_SET_PARENT,GUI_SET_PARENT,'+
  'GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_PARENT,WINDOW_QUERY_VISIBLE,GUI_QUERY_WINDOW_THREAD,'+
  'GUI_BEGIN_WINDOW_DESTROY,GUI_RELEASE_WINDOW,GUI_CLIENT_RECT,WINDOW_POSITION_VALIDATE_SHOW_TOP,'+
  'WINDOW_POSITION_VALIDATE_SHOW_BOTTOM,WINDOW_POSITION_COMMIT_SHOW_BOTTOM,'+
  'WINDOW_POSITION_COMMIT_SHOW_TOP,WINDOW_POSITION_VALIDATE,WINDOW_POSITION_COMMIT,'+
  'WINDOW_POSITION_VALIDATE_TOP,WINDOW_POSITION_COMMIT_TOP,'+
  'WINDOW_POSITION_VALIDATE_BOTTOM,WINDOW_POSITION_COMMIT_BOTTOM,'+
  'WINDOW_POSITION_VALIDATE_FRAME,WINDOW_POSITION_COMMIT_FRAME})');
const words=(count=4)=>Array.from(new Int32Array(gui.memory.buffer,gui.result(),count));
const command=(tid,hwnd,op,arg=0)=>gui.windowCommand(tid,hwnd,operations[op],arg);

assert.equal(gui.create(0),0);
const [,,pid,owner]=words();
assert.equal(gui.call(owner,operations.RPC_THREAD_CREATE,0,0),0);
const [,worker]=words();
assert.equal(gui.create(0),0);
const [,,,foreign]=words();
const name='CrossThreadReparent';
new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
  .set(Array.from(name,ch=>ch.charCodeAt(0)));
const atom=gui.registerClass(owner,name.length,0x140001000n);
const foreignAtom=gui.registerClass(foreign,name.length,0x140001000n);
function open(tid,x,y,style) {
  const hwnd=gui.openWindow(tid,60,40,0,tid===foreign ? foreignAtom : atom,style,0,0,x,y);
  assert.ok(hwnd);
  assert.equal(command(tid,hwnd,'GUI_RECORD_WINDOW_FRAME'),1);
  return hwnd;
}

const parent=open(owner,36,28,0x90000000), moving=open(worker,60,52,0x80000000);
const foreignParent=open(foreign,10,20,0x90000000);
assert.equal(command(worker,moving,'GUI_WINDOW_STYLE',0x40000000),1);
assert.equal(command(worker,moving,'GUI_PREPARE_SET_PARENT',foreignParent),1);
assert.equal(words()[0],50);
assert.equal(command(owner,moving,'GUI_PREPARE_SET_PARENT',parent),1);
assert.equal(words()[0],50);
assert.equal(command(worker,moving,'GUI_PREPARE_SET_PARENT',parent),1);
const [status,desktop,x,y]=words();
assert.equal(status,0);
assert.notEqual(desktop,parent);
assert.deepEqual([x,y],[60,52]);
assert.equal(command(worker,moving,'GUI_SET_PARENT',parent),1);
assert.deepEqual(words(),[0,desktop,60,52]);
assert.equal(command(worker,moving,'GUI_QUERY_WINDOW_RELATION',operations.WINDOW_QUERY_PARENT),1);
assert.deepEqual(words().slice(0,2),[0,parent]);
assert.equal(command(owner,moving,'GUI_QUERY_WINDOW_THREAD'),1);
assert.deepEqual(words(),[0,worker,pid,0]);

// Detach to the desktop without converting the WS_CHILD canvas into a shell.
assert.equal(command(worker,moving,'GUI_PREPARE_SET_PARENT'),1);
assert.deepEqual(words(),[0,parent,60,52]);
assert.equal(command(worker,moving,'GUI_SET_PARENT'),1);
assert.deepEqual(words(),[0,parent,60,52]);
assert.equal(command(worker,moving,'GUI_SET_PARENT',parent),1);
assert.deepEqual(words(),[0,desktop,60,52]);

const position=(tid,action,...bounds)=>gui.windowPosition(tid,moving,operations[action],...bounds);
const initial=[4,6,35,21];
// SetWindowPos can change the sibling order during WM_CREATE before
// the child has been shown. Only its thread may commit that operation.
for (const edge of ['TOP','BOTTOM']) {
  assert.equal(position(worker,'WINDOW_POSITION_VALIDATE_'+edge,...initial),1);
  assert.equal(position(foreign,'WINDOW_POSITION_COMMIT_'+edge,...initial),0);
  assert.equal(position(worker,'WINDOW_POSITION_COMMIT_'+edge,...initial),1);
  assert.equal(command(worker,moving,'GUI_QUERY_WINDOW_RELATION',operations.WINDOW_QUERY_VISIBLE),1);
  assert.deepEqual(words(2),[0,0]);
}
assert.equal(position(owner,'WINDOW_POSITION_VALIDATE_SHOW_TOP',...initial),0);
assert.equal(position(foreign,'WINDOW_POSITION_VALIDATE_SHOW_TOP',...initial),0);
assert.equal(position(worker,'WINDOW_POSITION_VALIDATE_SHOW_TOP',...initial),1);
assert.deepEqual(words(),initial);
assert.equal(command(worker,moving,'GUI_QUERY_WINDOW_RELATION',operations.WINDOW_QUERY_VISIBLE),1);
assert.deepEqual(words(2),[0,0]);
assert.equal(position(foreign,'WINDOW_POSITION_VALIDATE_SHOW_BOTTOM',...initial),0);
assert.equal(position(worker,'WINDOW_POSITION_VALIDATE_SHOW_BOTTOM',...initial),1);
assert.equal(position(worker,'WINDOW_POSITION_COMMIT_SHOW_BOTTOM',...initial),1);
assert.equal(command(worker,moving,'GUI_QUERY_WINDOW_RELATION',operations.WINDOW_QUERY_VISIBLE),1);
assert.deepEqual(words(2),[0,1]);
assert.equal(position(worker,'WINDOW_POSITION_COMMIT_SHOW_TOP',...initial),1);
assert.equal(command(worker,moving,'GUI_QUERY_WINDOW_RELATION',operations.WINDOW_QUERY_VISIBLE),1);
assert.deepEqual(words(2),[0,1]);
assert.equal(command(worker,moving,'GUI_CLIENT_RECT'),1);
assert.deepEqual(words(2),[35,21]);

const resized=[2,3,43,27];
assert.equal(position(worker,'WINDOW_POSITION_VALIDATE',...resized),1);
assert.equal(position(worker,'WINDOW_POSITION_COMMIT',...resized),1);
assert.deepEqual(words(),resized);
assert.equal(command(worker,moving,'GUI_CLIENT_RECT'),1);
assert.deepEqual(words(2),[43,27]);
assert.equal(command(worker,moving,'GUI_BEGIN_WINDOW_DESTROY',1),0);

// Reject out-of-bounds and overflowing WM_NCCALCSIZE results before
// changing either the old client or the origin of any of its children.
const frame=(tid,hwnd,action,...insets)=>gui.windowPosition(tid,hwnd,operations[action],36,28,60,40,...insets);
const applyFrame='WINDOW_POSITION_COMMIT_FRAME';
// A child with a parent in the same process can now recalculate its
// client area (including PE32 dialogs), still only from the owning thread.
assert.equal(frame(owner,moving,applyFrame,0,0,0,0),0);
assert.equal(frame(worker,moving,applyFrame,-1,0,0,0),0);
assert.equal(frame(worker,moving,applyFrame,1,2,3,4),1);
assert.equal(command(worker,moving,'GUI_CLIENT_RECT'),1);
assert.deepEqual(words(2),[56,34]);
assert.equal(frame(foreign,parent,applyFrame,4,0,4,4),0);
assert.equal(frame(owner,parent,'WINDOW_POSITION_VALIDATE_FRAME',4,0,4,4),1);
assert.deepEqual(words(),[36,28,52,36]);
// Zero-width clients are valid, negative client widths are not.
assert.equal(frame(owner,parent,'WINDOW_POSITION_VALIDATE_FRAME',1,0,59,0),1);
assert.deepEqual(words(),[36,28,0,40]);
for (const edges of [[-1,0,0,0],[1,0,60,0],[0,0,0,41],[0,0x7fffffff,0,2]])
  assert.equal(frame(owner,parent,applyFrame,...edges),0);
assert.equal(command(owner,parent,'GUI_CLIENT_RECT'),1);
assert.deepEqual(words(2),[60,40]);
assert.equal(frame(owner,parent,applyFrame,4,0,4,4),1);
assert.equal(command(owner,parent,'GUI_CLIENT_RECT'),1);
assert.deepEqual(words(2),[52,36]);

assert.equal(command(owner,parent,'GUI_BEGIN_WINDOW_DESTROY'),1);
assert.equal(command(owner,parent,'GUI_RELEASE_WINDOW'),1);
assert.equal(gui.nextMessage(worker),4);
assert.deepEqual(words(2),[0x80000002|0,moving]);
assert.equal(command(worker,moving,'GUI_BEGIN_WINDOW_DESTROY',1),1);
assert.equal(command(worker,moving,'GUI_RELEASE_WINDOW'),1);
assert.equal(command(owner,moving,'GUI_QUERY_WINDOW_THREAD'),1);
assert.equal(words()[0],1400);

// The browser adopts its helper's child HWND. Window operations must run
// on the helper's thread, including the final destruction notification.
assert.equal(gui.create(owner),0);
const [,,helperPid,helper]=words();
const helperAtom=gui.registerClass(helper,name.length,0x140002000n);
const host=open(owner,80,50,0x90000000);
const hidden=gui.openWindow(helper,20,30,0,helperAtom,0x80000000,0,0,10,15);
assert.ok(hidden);
assert.equal(command(helper,hidden,'GUI_RECORD_WINDOW_FRAME'),1);
const child=gui.openChildWindow(helper,hidden,10,10,0,helperAtom,0x58000000,0x280024,0n,4,6);
assert.ok(child);
assert.equal(command(helper,child,'GUI_RECORD_WINDOW_FRAME'),1);
const adopt=0x80000004,order=0x80000005;
const send=(tid,msg,wp,lp=0)=>gui.sendGuestWindow(tid,child,msg,BigInt(wp),BigInt(lp),0xffffffff);
assert.equal(send(foreign,adopt,foreignParent),5);
assert.equal(send(owner,adopt,foreignParent),5);
assert.equal(send(owner,adopt,host,1),5);
assert.equal(send(owner,order,1),5);
assert.equal(send(owner,adopt,host),0);
assert.equal(gui.nextMessage(helper),5);
assert.deepEqual(words(),[adopt|0,child,host,0]);
assert.equal(command(helper,child,'GUI_SET_PARENT',host),1);
assert.deepEqual(words(),[0,hidden,4,6]);
assert.equal(gui.replyGuestWindow(helper,BigInt(hidden)),0);
assert.equal(gui.guestWindowResult(owner),0);
assert.equal(words()[0],hidden);
assert.equal(command(owner,child,'GUI_QUERY_WINDOW_THREAD'),1);
assert.deepEqual(words(),[0,helper,helperPid,0]);
assert.equal(send(owner,order,2),5);
assert.equal(send(owner,order,1),0);
assert.equal(gui.nextMessage(helper),5);
assert.deepEqual(words(),[order|0,child,1,0]);
assert.equal(gui.windowPosition(helper,child,operations.WINDOW_POSITION_COMMIT_BOTTOM,4,6,10,10),1);
assert.equal(gui.replyGuestWindow(helper,1n),0);
assert.equal(gui.guestWindowResult(owner),0);
assert.equal(gui.windowPosition(owner,child,operations.WINDOW_POSITION_COMMIT,0,0,25,26),0);
assert.equal(gui.windowPosition(helper,child,operations.WINDOW_POSITION_COMMIT,0,0,25,26),1);
assert.equal(command(owner,host,'GUI_BEGIN_WINDOW_DESTROY'),1);
assert.equal(command(owner,host,'GUI_RELEASE_WINDOW'),1);
assert.equal(gui.nextMessage(helper),4);
assert.deepEqual(words(2),[0x80000002|0,child]);
assert.equal(command(helper,child,'GUI_BEGIN_WINDOW_DESTROY',1),1);
assert.equal(command(helper,child,'GUI_RELEASE_WINDOW'),1);
console.log('PASS cross-thread SetParent ownership, position, showing, resizing and deferred destruction');
