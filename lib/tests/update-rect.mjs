import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {join} from 'node:path';
import {runInNewContext} from 'node:vm';

const build=process.argv[2];
assert(build,'Usage: node lib/tests/update-rect.mjs RUNTIME_BUILD');
const asset=name=>readFileSync(join(build,'assets',name));
const gui=new WebAssembly.Instance(new WebAssembly.Module(asset('process-server.wasm')),
  {transport:{keysChanged(){},wake(){}}}).exports;
const [query,invalidate,validate,restore,rect,erase,ok,pending,needsErase,beginPaint]=runInNewContext(
  asset('process-services.js').toString()+
  '\n[UPDATE_RECT_QUERY,UPDATE_RECT_INVALIDATE,UPDATE_RECT_VALIDATE,UPDATE_RECT_RESTORE_ERASE,'+
  'UPDATE_RECT_HAS_RECT,UPDATE_RECT_ERASE,UPDATE_RECT_OK,UPDATE_RECT_PENDING,UPDATE_RECT_NEEDS_ERASE,GUI_BEGIN_PAINT]');
const words=()=>Array.from(new Int32Array(gui.memory.buffer,gui.result(),4));

assert.equal(gui.create(0),0);
const [,,,tid]=words();
const name='UpdateRectProbe';
new Uint16Array(gui.memory.buffer,gui.classNameBuffer(),name.length)
  .set(Array.from(name,ch=>ch.charCodeAt(0)));
const atom=gui.registerClass(tid,name.length,0x140001000n);
const hwnd=gui.openWindow(tid,64,48,0,atom,0x90000000,0,0,0,0);
assert.ok(hwnd);
const update=(operation,coords=[0,0,0,0])=>gui.updateRect(tid,hwnd,operation,...coords);

assert.equal(update(query),ok);
assert.deepEqual(words(),[0,0,0,0]);
assert.equal(update(invalidate|rect|erase,[-20,6,24,70]),ok);
assert.equal(update(invalidate|rect,[16,8,45,30]),ok);
assert.equal(update(query),ok|pending);
assert.deepEqual(words(),[0,6,45,48]);
assert.equal(update(validate|rect,[0,0,16,48]),ok);
assert.equal(update(query|erase),ok|pending|needsErase);
assert.deepEqual(words(),[16,6,45,48]);
assert.equal(update(query|erase),ok|pending);
assert.equal(update(restore),ok);
assert.equal(update(query|erase),ok|pending|needsErase);
assert.equal(update(validate),ok);
assert.equal(update(query),ok);
assert.deepEqual(words(),[0,0,0,0]);
assert.equal(update(invalidate|rect,[1,1,2,2]),ok);
assert.equal(gui.windowCommand(tid,hwnd,beginPaint,0),1);
assert.equal(update(query),ok);
assert.equal(gui.updateRect(tid,0,query,0,0,0,0),0);
console.log('PASS Wine paint-region union, validation, bounds, erase state and BeginPaint cleanup');
