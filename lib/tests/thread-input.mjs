import assert from 'node:assert/strict';
import {runInNewContext} from 'node:vm';

export function checkThreadInput(read) {
  const asset=name=>read('assets/'+name);
  const server=new WebAssembly.Instance(new WebAssembly.Module(asset('process-server.wasm')),
    {transport:{keysChanged(){},wake(){}}}).exports;
  const [activate,recordFrame,newThread,endThread]=runInNewContext(asset('process-services.js').toString()+
    '\n[GUI_HOST_ACTIVATE,GUI_RECORD_WINDOW_FRAME,RPC_THREAD_CREATE,RPC_THREAD_EXIT]');
  const values=()=>Array.from(new Uint32Array(server.memory.buffer,server.result(),4));
  function makeThread(name) {
    assert.equal(server.create(0),0);
    const [,,pid,tid]=values();
    if (!name) return {tid,pid};
    new Uint16Array(server.memory.buffer,server.classNameBuffer(),name.length)
      .set(Array.from(name,ch=>ch.charCodeAt(0)));
    const atom=server.registerClass(tid,name.length,0x140001000n);
    const hwnd=server.openWindow(tid,64,64,0,atom,0x90000000,0,0,0,0);
    assert.ok(hwnd);
    assert.equal(server.windowCommand(tid,hwnd,recordFrame,0),1);
    assert.equal(server.windowCommand(tid,hwnd,activate,0),1);
    return {tid,pid,hwnd};
  }
  const a=makeThread('InputA'),b=makeThread('InputB'),c=makeThread('InputC'),d=makeThread('InputD');
  const other=makeThread();
  const snapshot=({tid})=>server.readKeyboardSnapshot(tid);
  const key=t=>new Uint8Array(server.memory.buffer,snapshot(t),256)[0x83];
  function press({tid}) {
    const bytes=new Uint8Array(server.memory.buffer,server.keyboardRequest(),256);
    bytes.fill(0);
    bytes[0x83]=0x80;
    assert.equal(server.setKeyboardSnapshot(tid),0);
  }
  function checkFocus(t,expected) {
    assert.equal(server.queryGuiThreadInfo(a.tid,t.tid),0);
    const info=new Uint32Array(server.memory.buffer,server.guiThreadInfoBuffer(),11);
    assert.equal(info[1],expected);
    assert.equal(info[2],expected);
  }
  function link(x,y,enabled=true,expected=0) {
    assert.equal(server.attachThreadInput(a.tid,x.tid,y.tid,enabled)>>>0,expected);
  }
  const invalid=0xc000000d;
  link(a,a,true,invalid);
  link(a,{tid:0},true,invalid);
  link(a,other,true,invalid);
  link(a,b,false,invalid);
  press(a);
  assert.equal(key(a),128);
  assert.equal(key(b),0);
  link(a,b);
  checkFocus(a,b.hwnd);
  checkFocus(b,b.hwnd);
  assert.equal(key(a),0);
  press(a);
  assert.equal(key(b),128);
  link(a,b);
  link(b,a,false);
  assert.equal(key(b),128);
  link(a,b,false);
  assert.equal(key(a),0);
  assert.equal(key(b),0);
  checkFocus(a,0);
  checkFocus(b,b.hwnd);
  link(a,b,false,invalid);
  // A cycle keeps sharing input when one edge is removed.
  link(a,b);link(b,c);link(a,c);link(c,d);
  press(d);
  link(a,c,false);
  assert.equal(key(a),128);
  assert.equal(snapshot(d),snapshot(a));
  // Splitting a chain preserves both connected components.
  link(b,c,false);
  assert.equal(snapshot(a),snapshot(b));
  assert.equal(snapshot(c),snapshot(d));
  assert.notEqual(snapshot(a),snapshot(c));
  press(c);
  assert.equal(key(d),128);
  assert.equal(key(b),0);
  link(a,b,false);link(c,d,false);
  // An exiting thread cannot leave its two neighbors implicitly attached.
  assert.equal(server.call(a.tid,newThread,0,0),0);
  const [,bridge]=values();
  assert.equal(server.attachThreadInput(bridge,bridge,a.tid,1),0);
  assert.equal(server.attachThreadInput(bridge,b.tid,bridge,1),0);
  assert.equal(snapshot(a),snapshot(b));
  assert.equal(server.call(bridge,endThread,0xfffffffe,0),0);
  assert.notEqual(snapshot(a),snapshot(b));
  link(a,{tid:bridge},false,invalid);
  console.log('Thread input shares keyboard and focus across desktop processes and splits connected queues');
}
