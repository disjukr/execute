import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {runInNewContext} from 'node:vm';

const build=process.argv[2];
assert(build,'Usage: node lib/tests/window-reparent-thread.mjs RUNTIME_BUILD');
const asset=name=>readFileSync(join(build,'assets',name));
const gui=new WebAssembly.Instance(new WebAssembly.Module(asset('process-server.wasm')),
  {transport:{wake(){}}}).exports;
const operations=runInNewContext(asset('process-services.js').toString()+
  '\n({RPC_THREAD_CREATE,GUI_RECORD_WINDOW_FRAME,GUI_WINDOW_STYLE,GUI_PREPARE_SET_PARENT,GUI_SET_PARENT,'+
  'GUI_QUERY_WINDOW_RELATION,WINDOW_QUERY_PARENT,GUI_QUERY_WINDOW_THREAD,GUI_BEGIN_WINDOW_DESTROY,GUI_RELEASE_WINDOW})');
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
assert.deepEqual([x,y],[24,24]);
assert.equal(command(worker,moving,'GUI_SET_PARENT',parent),1);
assert.deepEqual(words(),[0,desktop,24,24]);
assert.equal(command(worker,moving,'GUI_QUERY_WINDOW_RELATION',operations.WINDOW_QUERY_PARENT),1);
assert.deepEqual(words().slice(0,2),[0,parent]);
assert.equal(command(owner,moving,'GUI_QUERY_WINDOW_THREAD'),1);
assert.deepEqual(words(),[0,worker,pid,0]);
assert.equal(command(worker,moving,'GUI_BEGIN_WINDOW_DESTROY',1),0);

assert.equal(command(owner,parent,'GUI_BEGIN_WINDOW_DESTROY'),1);
assert.equal(command(owner,parent,'GUI_RELEASE_WINDOW'),1);
assert.equal(gui.nextMessage(worker),4);
assert.deepEqual(words(2),[0x80000002|0,moving]);
assert.equal(command(worker,moving,'GUI_BEGIN_WINDOW_DESTROY',1),1);
assert.equal(command(worker,moving,'GUI_RELEASE_WINDOW'),1);
assert.equal(command(owner,moving,'GUI_QUERY_WINDOW_THREAD'),1);
assert.equal(words()[0],1400);
console.log('PASS cross-thread SetParent ownership, screen position and deferred destruction');
