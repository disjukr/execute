// SPDX-License-Identifier: MIT
import assert from 'node:assert/strict';
import { createLoopback } from '../browser/loopback.js';

// Both clients issue requests from slot zero. A PID can be reused after exit.
const endpoint = pid => ({pid, networkState:new Int32Array(new SharedArrayBuffer(11*4))});
const server=endpoint(1), client=endpoint(2), other=endpoint(3);
const address=Uint8Array.of(2,0,0x17,0x77,127,0,0,1,0,0,0,0,0,0,0,0);
const listen={action:'localListen', family:2, address, slot:0, serial:7, capacity:3, backlog:1};
const dial={action:'localConnect', family:2, address, slot:0, serial:2, capacity:8,
  sourceIP:0x0100007f, sourcePort:0x12c0};
const accept={action:'localAccept', slot:1, serial:8, listenerSlot:0, listenerSerial:7,
  buffer:new SharedArrayBuffer(32)};
const {request, release}=createLoopback();
const send=(bytes, peer=client)=>request(peer,{action:'send',slot:0,serial:2,bytes:Uint8Array.from(bytes)});
const status=(owner,slot)=>Array.from(owner.networkState.slice(2+slot*5,6+slot*5));
function read(length, peek=false) {
  const buffer=new SharedArrayBuffer(28+length);
  const {status,values:[n]}=request(server,{action:'receive',buffer,length,peek,slot:1,serial:8});
  assert.equal(status,0);
  return Array.from(new Uint8Array(buffer,28,n));
}

assert.equal(request(server,{...listen, address:new Uint8Array(16)}).status,10022);
assert.equal(request(server,listen).status,0);
assert.equal(request(other,{...listen, address:address.map((b,i)=>i>=4 ? 0 : b)}).status,10048);
assert.equal(request(server,accept).status,10035);
assert.equal(createLoopback().request(client,dial).status,10049); // isolation
assert.equal(request(client,dial).status,0);
assert.equal(request(other,dial).status,10061); // full backlog, never retry on the host
assert.deepEqual(status(server,0),[7,4,0,0]);
assert.deepEqual(send([10,11]),{status:0,values:[2]}); // queued before accept
assert.deepEqual(send([12,13]),{status:0,values:[1]});
assert.equal(send([14]).status,10035);
assert.deepEqual(status(client,0),[2,0,0,0]);
assert.equal(request(server,{...accept,listenerSerial:6}).status,10022);
assert.equal(request(server,accept).status,0);
assert.deepEqual(new Uint8Array(accept.buffer,0,16),address);
assert.deepEqual(Array.from(new Uint8Array(accept.buffer,16,8)),[2,0,0xc0,0x12,127,0,0,1]);
assert.deepEqual(status(server,0),[7,0,0,0]);
assert.deepEqual(status(server,1),[8,6,3,0]);
assert.deepEqual(read(8,true),[10,11,12]);
assert.deepEqual(read(1),[10]);
assert.deepEqual(status(client,0),[2,2,0,0]);
assert.equal(request(server,{action:'localCapacity',slot:1,serial:8,capacity:5}).status,0);
assert.deepEqual(send([13,14,15,16]),{status:0,values:[3]});
assert.equal(request(client,{action:'shutdown',slot:0,serial:2}).status,0);
assert.equal(send([17]).status,10058);
assert.deepEqual(status(server,1),[8,14,5,0]);
assert.deepEqual(read(3),[11,12,13]);
assert.deepEqual(read(4),[14,15]);
assert.deepEqual(read(1),[]);
assert.equal(request(server,{action:'close',slot:1,serial:6}).status,10038);
assert.equal(request(server,{action:'send',slot:1,serial:8,bytes:Uint8Array.of(42)}).status,0);
assert.equal(request(other,dial).status,0);
release(server);
assert.deepEqual(status(client,0),[2,12,1,0]); // drain an accepted socket after exit
assert.deepEqual(status(other,0),[2,8,0,10054]); // unaccepted socket reset
assert.equal(request(other,{action:'receive',slot:0,serial:2}).status,10054);
assert.equal(request(endpoint(1),dial).status,10049);
assert.equal(request(endpoint(2),{action:'send',slot:0,serial:2}),undefined);
assert.equal(request(client,{action:'close',slot:0,serial:2}).status,0);
release(other);
assert.equal(request(server,listen).status,0);
release(server);
