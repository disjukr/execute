import assert from 'node:assert/strict';
import {runInNewContext} from 'node:vm';

export function checkProcessTimes(read) {
  const server=new WebAssembly.Instance(new WebAssembly.Module(read('assets/process-server.wasm')),
    {transport:{keysChanged(){},wake(){}}}).exports;
  const [create,times,close,exit]=runInNewContext(read('assets/process-services.js').toString()+
    '\n([RPC_THREAD_CREATE,RPC_THREAD_TIMES,RPC_NATIVE_OBJECT_CLOSE,RPC_THREAD_EXIT])');
  const values=()=>new Uint32Array(server.memory.buffer,server.result(),8);
  assert.equal(server.create(0),0);
  const [,,parent,caller]=values();
  assert.equal(server.create(caller),0);
  const [process,thread,pid,tid]=values();
  assert.equal(server.call(tid,create,0,0),0);
  const [other,otherTid]=values();
  function count(handle,mode) {
    assert.equal(server.call(caller,times,handle,mode),0);
    const words=values();
    return BigInt(words[6])+(BigInt(words[7])<<32n);
  }
  assert.equal(count(process,3),0n);
  // Include the last sample even if a thread no longer has an open handle.
  assert.equal(server.call(tid,close,other,0),0);
  server.accountThreadTime(otherTid,11,0,0xffffffff,1);
  assert.equal(server.call(otherTid,exit,-2,0),0);
  assert.equal(count(process,3),0x1ffffffffn);
  // Repeated samples for the same thread contribute just the delta.
  server.accountThreadTime(tid,23,0,1,0);
  server.accountThreadTime(tid,24,0,2,0);
  assert.equal(count(thread,2),2n);
  assert.equal(count(process,3),0x200000001n);
  assert.equal(count(process,1),35n);
  assert.equal(count(-1,3),0n);
  assert.equal(server.call(caller,times,process,4)>>>0,0xc000000d);
  assert.equal(server.duplicateObject(caller,-1,process,-1,0x100000,0,0),0);
  const restricted=values()[0];
  assert.equal(server.call(caller,times,restricted,3)>>>0,0xc0000022);
  server.finishProcess(pid,0);
  assert.equal(count(process,3),0x200000001n);
  server.finishProcess(parent,0);
}
