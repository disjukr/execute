import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {runInNewContext} from 'node:vm';

const build=process.argv[2];
assert(build,'Usage: node lib/tests/scroll-state.mjs RUNTIME_BUILD');
const asset=name=>readFileSync(join(build,'assets',name));
const gui=new WebAssembly.Instance(new WebAssembly.Module(asset('process-server.wasm')),
  {transport:{keysChanged(){},wake(){}}}).exports;
const [createChild,release,show,enable]=runInNewContext(asset('process-services.js').toString()+
  '\n[GUI_CREATE_CHILD,GUI_RELEASE_WINDOW,SCROLL_STATE_SHOW,SCROLL_STATE_ENABLE]');
const result=(count=4)=>Array.from(new Int32Array(gui.memory.buffer,gui.result(),count));
const horizontal=0, vertical=1, both=3;
const range=1, page=2, position=4, previous=0x1000;

assert.equal(gui.create(0),0);
const [,,,tid]=result();
const name='ScrollbarProbe';
new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
  .set(Array.from(name,ch=>ch.charCodeAt(0)));
const atom=gui.registerClass(tid,name.length,0x140001000n);
const parent=gui.openWindow(tid,64,64,0,atom,0x90000000,0,0,0,0);
assert.ok(parent);
assert.equal(gui.windowCommand(tid,parent,createChild,atom),1);
const [child]=result();
assert.ok(child);

function state(hwnd,bar) {
  assert.equal(gui.getScrollState(tid,hwnd,bar),0);
  return result(6);
}

const set=(bar,mask,min,max,size,pos)=>gui.setScrollState(tid,child,bar,mask,min,max,size,pos);
const control=(bar,action,value)=>gui.controlScrollState(tid,child,bar,action,value);
assert.equal(set(vertical,range|page|position,-5,25,5,100),0);
assert.deepEqual(result(2),[21,1]);
assert.deepEqual(state(child,vertical),[-5,25,5,21,1,0]);
assert.equal(set(vertical,position|previous,0,0,0,-100),0);
assert.equal(result(1)[0],21);
assert.deepEqual(state(child,vertical),[-5,25,5,-5,1,0]);
assert.equal(control(both,show,1),0);
assert.equal(result(1)[0],1);
assert.deepEqual(state(child,horizontal),[0,100,0,0,1,0]);
assert.equal(control(horizontal,enable,1),0);
assert.equal(result(1)[0],1);
assert.deepEqual(state(child,horizontal),[0,100,0,0,1,1]);
assert.equal(control(horizontal,enable,1),0);
assert.equal(result(1)[0],0);
assert.equal(control(both,enable,3),0);
assert.equal(result(1)[0],3);
assert.deepEqual(state(child,vertical),[-5,25,5,-5,1,3]);
assert.equal(control(both,show,0),0);
assert.equal(result(1)[0],3);
assert.deepEqual(state(child,vertical),[-5,25,5,-5,0,3]);
assert.equal(gui.getScrollState(tid,parent,vertical),1447);
assert.equal(gui.windowCommand(tid,child,release,0),1);
assert.equal(gui.getScrollState(tid,child,vertical),1400);
console.log('PASS Wine child nonclient scrollbar range, position, arrow state and visibility');
