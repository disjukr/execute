import assert from 'node:assert/strict';
import {createGuestSectionTable} from '../browser/guest-sections.js';
import {createSectionLeases,reuseSectionLease} from '../browser/section-leases.js';

function checkSectionLeases() {
  const events=[];
  function process(name) {
    return {sectionTable:{commit(writes) { events.push([name,...writes]); }}};
  }
  const caller=(owner,tid)=>({owner,tid,sectionPermit:new Int32Array(new SharedArrayBuffer(4)),live:true});
  const a=process('a'),b=process('b'),c=process('c');
  const one=caller(a,1),two=caller(a,2),three=caller(b,3),four=caller(c,4);
  const leases=createSectionLeases(w=>w.live,(w,status)=>events.push([w.tid,status]));
  const enter=w=>reuseSectionLease(w.sectionPermit,{op:'sectionBegin'});
  const leave=(w,writes=[])=>reuseSectionLease(w.sectionPermit,{op:'sectionEnd',writes});
  assert.ok(!enter(one));
  leases.begin(one);
  assert.ok(leave(one));
  assert.ok(enter(one));
  leases.begin(two);
  assert.ok(leave(two));
  // One active reader and one idle permit. Revocation of the active
  // reader must force an acknowledgement before the other process runs.
  leases.begin(three);
  assert.ok(!enter(two));
  assert.ok(!leave(one));
  assert.deepEqual(events.splice(0),[[1,0],[2,0]]);
  leases.end(one,[]);
  assert.deepEqual(events.splice(0),[['a'],[3,0],[1,0]]);
  // A writer always hands its pages back and only then reuses its grant.
  assert.ok(!leave(three,[7]));
  leases.end(three,[7]);
  assert.ok(enter(three));
  assert.ok(leave(three));
  leases.begin(one);
  assert.ok(!enter(three));
  assert.deepEqual(events.splice(0),[['b',7],[3,0],[1,0]]);
  // Two processes are queued. A dead thread cannot acquire the next
  // grant and stopping the owner must wake the surviving waiter.
  leases.begin(three);
  leases.begin(four);
  three.live=false;
  leases.release(a,1);
  assert.deepEqual(events.splice(0),[[3,0xc000004b],[4,0]]);
  assert.ok(leave(four));
  leases.release(c);
  assert.ok(!enter(four));
  leases.end(two,[9]);
  assert.deepEqual(events,[[2,0xc0000022]]);
}

function checkFramePages() {
  const views=[1,2,3].map(page=>({
    table:createGuestSectionTable(),
    bytes:new Uint8Array(new SharedArrayBuffer((page+2)*4096),page*4096),
  }));
  const [writer,reader,extra]=views;
  const [a,b,c]=views.map(v=>v.bytes);
  a.fill(0x80);
  writer.table.publish(4,a,7,4,0x8000000,0);
  function connect({table,bytes}) {
    table.duplicate(4,writer.table.handles.get(4),7,0);
    assert.ok(table.importFrames(table.handles.get(4),bytes));
  }
  connect(reader);
  // Both processes changed the second byte of one pixel. Preserve the
  // first writer's value as well as the disjoint low and high bytes.
  for (const offset of [0,20,40,60,4092,4096,8188]) {
    a[offset]=1;
    a[offset+1]=2;
    b[offset+1]=3;
    b[offset+3]=255;
  }
  reader.table.commit([2]);
  for (const offset of [0,20,40,60,4092]) {
    assert.deepEqual([...a.slice(offset,offset+4)],[1,2,128,255]);
    assert.deepEqual(a.slice(offset,offset+4),b.slice(offset,offset+4));
  }
  assert.deepEqual([...a.slice(4096,4100)],[1,2,128,128]);
  assert.deepEqual([...b.slice(4096,4100)],[128,3,128,255]);
  writer.table.commit([2]);
  assert.deepEqual([...b.slice(-4)],[1,2,128,255]);
  assert.deepEqual(a,b);
  // Interleave competing stores at the comparison itself. If the first
  // exchange fails, the old low byte in b must not roll a[32] back.
  const compare=Atomics.compareExchange;
  let races=0;
  try {
    Atomics.compareExchange=(view,index,seen,next)=>{
      if (view.buffer===b.buffer && index===8) {
        if (races===0) { b[33]=22; b[34]=23; }
        if (races===1) b[35]=17;
        races++;
      }
      return compare(view,index,seen,next);
    };
    a[32]=12;
    a[33]=15;
    writer.table.commit([1]);
  } finally {
    Atomics.compareExchange=compare;
  }
  assert.deepEqual([...a.slice(32,36)],[12,22,23,17]);
  assert.deepEqual(a,b);
  // Add and remove a third mapping. The current pair must follow the
  // set of live views even if the original producer disappears.
  connect(extra);
  a[6]=4;
  b[5]=7;
  c[6]=9;
  c[7]=0;
  extra.table.commit([3]);
  assert.deepEqual([...a.slice(4,8)],[128,7,4,0]);
  assert.deepEqual(a,b);
  assert.deepEqual(a,c);
  writer.table.release();
  b[8190]=12;
  c[8189]=0;
  reader.table.commit([3]);
  assert.deepEqual([...b.slice(-4)],[1,0,12,255]);
  assert.deepEqual(b,c);
  assert.deepEqual([...a.slice(-4)],[1,2,128,255]);
  reader.table.release();
  extra.table.release();
}

export function checkGuestSections() {
  checkSectionLeases();
  checkFramePages();
  const nativeActivity=new Int32Array(new SharedArrayBuffer(4));
  const parent=createGuestSectionTable(nativeActivity),child=createGuestSectionTable(nativeActivity);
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
  // Consuming a completed copy must keep unrelated bits in the same
  // bitmap word. A second handoff without a store must skip that page.
  a[10]=32;
  Atomics.or(parent.storedPages,0,7);
  // A CPU-only process group skips the native sweep, even after a
  // successful CPU commit. Publication enables it on the peer too.
  child.synchronize();
  assert.equal(b[10],0);
  assert.equal(parent.storedPages[0],7);
  Atomics.store(nativeActivity,0,1);
  child.synchronize();
  assert.equal(b[10],32);
  assert.equal(parent.storedPages[0],5);
  a[10]=33;
  child.synchronize();
  assert.equal(b[10],32);
  Atomics.or(parent.storedPages,0,2);
  parent.synchronize();
  assert.equal(b[10],33);
  Atomics.store(parent.storedPages,0,0);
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
  // A native view still requires comparison after the first write.
  b[6]=7;
  Atomics.or(parent.storedPages,0,2);
  child.synchronize();
  assert.equal(a[6],7);
  assert.equal(parent.storedPages[0],0);
  assert.equal(parent.nativePages[0],2);
  // A pending duplicate outlives all source mappings. Reusing a frame
  // for a new object must neither change the duplicate nor inherit bytes.
  child.duplicate(16,parent.handles.get(8),5,0);
  parent.publish(8,null);
  a[1]=99;
  Atomics.or(parent.storedPages,0,2);
  parent.publish(0,a);
  assert.equal(parent.bitmap[0],0);
  assert.equal(parent.nativePages[0],0);
  assert.equal(parent.storedPages[0],0);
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

  // A multi-page store can span the sign bit and the following word.
  const src=new Uint8Array(new SharedArrayBuffer(33*4096),31*4096);
  const dst=new Uint8Array(new SharedArrayBuffer(3*4096),4096);
  parent.publish(40,src,7,4,0x8000000,0);
  child.duplicate(44,parent.handles.get(40),7,0);
  assert.ok(child.importFrames(child.handles.get(44),dst));
  src[4095]=1;
  src[4096]=2;
  Atomics.or(parent.storedPages,0,1<<31);
  Atomics.or(parent.storedPages,1,1);
  child.synchronize();
  assert.deepEqual([...dst.slice(4095,4097)],[1,2]);
  assert.deepEqual([...parent.storedPages.slice(0,2)],[0,0]);
  child.release();
  parent.release();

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
