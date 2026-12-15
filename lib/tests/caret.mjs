import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {runInNewContext} from 'node:vm';

const build=process.argv[2];
assert(build,'Usage: node lib/tests/caret.mjs RUNTIME_BUILD');
const asset=name=>readFileSync(join(build,'assets',name));
const gui=new WebAssembly.Instance(new WebAssembly.Module(asset('process-server.wasm')),
  {transport:{keysChanged(){},wake(){}}}).exports;
const [create,destroy,show,hide,getPosition,setPosition,release]=runInNewContext(
  asset('process-services.js').toString()+
  '\n[CARET_CREATE,CARET_DESTROY,CARET_SHOW,CARET_HIDE,CARET_GET_POSITION,CARET_SET_POSITION,GUI_RELEASE_WINDOW]');
const words=(buffer,count)=>Array.from(new Int32Array(gui.memory.buffer,buffer,count));
const result=()=>words(gui.result(),4);

function threadWithWindow() {
  assert.equal(gui.create(0),0);
  const [,,,tid]=result();
  const name='CaretProbe';
  new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
    .set(Array.from(name,ch=>ch.charCodeAt(0)));
  const atom=gui.registerClass(tid,name.length,0x140001000n);
  const hwnd=gui.openWindow(tid,64,64,0,atom,0x80000000,0,0,0,0);
  assert.ok(hwnd);
  return {tid,hwnd};
}

const owner=threadWithWindow(), foreign=threadWithWindow();
const caret=(action,hwnd=0,x=0,y=0)=>gui.caret(owner.tid,hwnd,action,x,y);
function caretInfo() {
  assert.equal(gui.queryGuiThreadInfo(owner.tid,owner.tid),0);
  return words(gui.guiThreadInfoBuffer(),11).slice(6);
}

assert.equal(caret(create,foreign.hwnd,2,9),5);
assert.equal(caret(create,owner.hwnd,2,9),0);
assert.equal(caret(setPosition,0,-5,7),0);
assert.equal(caret(getPosition),0);
assert.deepEqual(result().slice(0,2),[-5,7]);
assert.deepEqual(caretInfo(),[owner.hwnd,-5,7,-3,16]);
assert.equal(caret(hide,foreign.hwnd),5);
assert.equal(caret(hide,owner.hwnd),0);
assert.equal(caret(show,owner.hwnd),0);
assert.equal(result()[0],0,'one hide is still outstanding');
assert.equal(caret(show,owner.hwnd),0);
assert.deepEqual(words(gui.result(),5),[owner.hwnd,-5,7,-3,16]);
assert.equal(caret(setPosition,0,12,4),0);
assert.deepEqual(words(gui.result(),5),[owner.hwnd,12,4,14,13]);
assert.equal(caret(setPosition,0,-5,7),0);
assert.equal(caret(setPosition,0,2147483647,7),87);
assert.deepEqual(caretInfo(),[owner.hwnd,-5,7,-3,16]);
assert.equal(caret(destroy),0);
assert.equal(result()[0],0);
assert.deepEqual(caretInfo(),[0,0,0,0,0]);
assert.equal(caret(create,owner.hwnd,2,9),0);
assert.equal(gui.windowCommand(owner.tid,owner.hwnd,release,0),1);
assert.deepEqual(caretInfo(),[0,0,0,0,0]);
console.log('PASS Wine caret ownership, geometry and cleanup');
