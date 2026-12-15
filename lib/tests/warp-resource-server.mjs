// Run with node lib/tests/warp-resource-server.mjs PATH_TO_PROCESS_SERVER_WASM.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

const path=process.argv[2];
assert(path, 'Pass the path to process-server.wasm');
const {instance}=await WebAssembly.instantiate(readFileSync(path),{transport:{keysChanged(){},wake(){}}});
const server=instance.exports;
const result=()=>new Uint32Array(server.memory.buffer,server.result(),4);

const EVENT_CREATE=15, CLOSE=17, DUPLICATE=36, COMPARE=38;
const SHARE=41, QUERY=42, LIVE=43;
const INVALID_HANDLE=0xc0000008, INVALID_PARAMETER=0xc000000d, TYPE_MISMATCH=0xc0000024;

function createProcess() {
  assert.equal(server.create(0,0,0)>>>0,0);
  return {pid:result()[2],tid:result()[3]};
}

function call(process,op,handle,argument=0,status=0) {
  assert.equal(server.call(process.tid,op,handle,argument)>>>0,status);
  return result()[0];
}

const first=createProcess(), second=createProcess();
const backing=0xd0123456, unrelated=0xd0123457;
assert.equal(call(first,LIVE,backing),0);
call(first,SHARE,0,0,INVALID_PARAMETER);
const share=call(first,SHARE,backing,0x80000001);
assert(share);
assert.equal(call(first,QUERY,share),backing);
assert.equal(call(first,LIVE,backing),1);
assert.equal(call(first,LIVE,unrelated),0);
assert.equal(call(second,LIVE,backing),0);
call(second,QUERY,share,0,INVALID_HANDLE);

const event=call(first,EVENT_CREATE,0x1f0003);
call(first,QUERY,event,0,TYPE_MISMATCH);
call(first,CLOSE,event);

const independent=call(first,SHARE,backing,0);
const duplicate=call(first,DUPLICATE,share);
assert(duplicate && duplicate!==share && duplicate!==independent);
call(first,COMPARE,share,duplicate);
call(first,CLOSE,share);
call(first,QUERY,share,0,INVALID_HANDLE);
assert.equal(call(first,QUERY,duplicate),backing);
call(first,CLOSE,independent);
assert.equal(call(first,LIVE,backing),1);

const other=call(second,SHARE,backing,0);
call(first,CLOSE,duplicate);
assert.equal(call(first,LIVE,backing),0);
assert.equal(call(second,QUERY,other),backing);
assert.equal(call(second,LIVE,backing),1);
server.finishProcess(first.pid,0);
assert.equal(call(second,LIVE,backing),1);
call(second,CLOSE,other);
assert.equal(call(second,LIVE,backing),0);
server.finishProcess(second.pid,0);
console.log('Wine server texture handles passed type, ownership, duplication, and lifetime checks');
