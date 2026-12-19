import assert from 'node:assert/strict';
import {createGuestSectionTable} from '../browser/guest-sections.js';

export function checkGuestSections() {
  const parent=createGuestSectionTable(),child=createGuestSectionTable();
  const a=new Uint8Array(new SharedArrayBuffer(8192),4096,4096);
  const b=new Uint8Array(new SharedArrayBuffer(8192),4096,4096);
  a[1]=42;
  parent.publish(4,a,7,4,0x8000000,1);
  assert.equal(parent.bitmap[0],0);
  parent.publish(8,a,5,4,0x8000000,0);
  child.duplicate(12,parent.handles.get(8),5,0);
  assert.equal(parent.bitmap[0],2);
  const source=child.handles.get(12);
  assert.equal(source.access,5);
  assert.equal(child.importFrames(source,b.subarray(4)),false);
  assert.ok(child.importFrames(source,b));
  assert.equal(child.bitmap[0],2);
  child.publish(12,b,5,4,0x8000000,0);
  assert.equal(b[1],42);
  // Closing handles leaves mapped views live. Preserve independent byte
  // writes within a word and at opposite ends of the last page.
  parent.publish(4,null);
  child.publish(12,null);
  a[9]=31;
  parent.commit([0]);
  parent.synchronize();
  assert.equal(b[9],0);
  parent.commit([1]);
  assert.equal(b[9],31);
  a[0]=12;
  b[2]=23;
  a[4095]=91;
  b[4091]=70;
  Atomics.or(parent.nativePages,0,2);
  child.synchronize();
  assert.deepEqual(a,b);
  assert.deepEqual([...a.slice(0,3)],[12,42,23]);
  assert.equal(a[4091],70);
  assert.equal(b[4095],91);
  // A pending duplicate outlives all source mappings. Reusing a frame
  // for a new object must neither change the duplicate nor inherit bytes.
  child.duplicate(16,parent.handles.get(8),5,0);
  parent.publish(8,null);
  a[1]=99;
  parent.publish(0,a);
  assert.equal(parent.bitmap[0],0);
  assert.equal(parent.nativePages[0],0);
  a.fill(0);
  parent.publish(20,a,7,4,0x8000000,0);
  child.publish(0,b);
  b.fill(0);
  assert.ok(child.importFrames(child.handles.get(16),b));
  assert.equal(b[1],99);
  b[1]=50;
  child.synchronize();
  assert.equal(a[1],0);
  child.release();
  assert.equal(child.bitmap[0],0);
  parent.release();
  assert.equal(child.handles.size+parent.handles.size,0);

  // The source owner can publish an update before it observes a remote
  // DUPLICATE_CLOSE_SOURCE. Ignore it until the owner reaps that handle.
  for (let handle=4;handle<=24;handle+=4) parent.publish(handle,a,5,4,0x8000000,handle===24 ? 2 : 0);
  for (let handle=4;handle<=24;handle+=4) parent.retire(handle);
  assert.equal(parent.handles.size,1);
  assert.equal(parent.handles.get(24).flags,2);
  assert.equal(Atomics.load(parent.pending,0),1);
  parent.publish(4,a,7,4,0x8000000,0);
  assert.equal(parent.handles.has(4),false);
  assert.deepEqual(parent.reap(),[4,8,12,16]);
  assert.equal(Atomics.load(parent.pending,0),1);
  parent.publish(4,a,7,4,0x8000000,0);
  assert.equal(parent.handles.get(4).access,7);
  assert.deepEqual(parent.reap(),[20]);
  assert.equal(Atomics.load(parent.pending,0),0);
  parent.retire(4);
  parent.release();
  assert.deepEqual(parent.reap(),[]);
  assert.equal(Atomics.load(parent.pending,0),0);
}
