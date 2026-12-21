import assert from 'node:assert/strict';
import { createGuestNetwork } from '../browser/network-host.js';

const adapter = {
  index: 4, type: 6, name: 'eth0', description: '이더넷',
  physicalAddress: Uint8Array.of(2, 0, 0, 0, 0, 1),
  addresses: [{ip: '192.0.2.1', mask: '255.255.255.0'}]
};
const buffer = new SharedArrayBuffer(256 * 1024);
const state = new Int32Array(new SharedArrayBuffer(4));
const request = (network, output = buffer) =>
  network.request(1, state, {action: 'adapters', buffer: output});
const get = async (adapters, output) => {
  const host = createGuestNetwork({async getAdaptersInfo() {return adapters;}});
  try { return await request(host, output); } finally { host.release(); }
};

assert.equal((await request(createGuestNetwork({}))).status, 232);
assert.equal((await get([])).status, 232);
assert.equal((await get([{type: 24, index: 1}])).status, 232);
{
  const host = createGuestNetwork({async getAdaptersInfo() { return [{...adapter, type:24, index:1}]; }});
  try {
    const info=await host.request(1,state,{action:'adapters',buffer,includeLoopback:true});
    assert.equal(info.status,0);
    assert.equal(new DataView(buffer).getUint32(8,true),24);
  } finally { host.release(); }
}
assert.equal((await get([adapter], new SharedArrayBuffer(8))).status, 87);
for (const field of [
  {operStatus: 0}, {operStatus: 8}, {operStatus: 1.2}, {operStatus: null},
  {physicalAddress: new Uint8Array(9)}, {type: -1}, {index: 2 ** 32}, {description: 'x'.repeat(132)},
  {name: 'bad\0name'}, {gateway: '::1'}, {dhcpServer: '256.1.2.3'},
  {addresses: [{ip: 'invalid', mask: '255.255.255.0'}]},
  {addresses: new Array(8192).fill(adapter.addresses[0])}
]) assert.equal((await get([{...adapter, ...field}])).status, 13);
new Uint8Array(buffer).fill(255);
assert.deepEqual(await get([adapter]), {status: 0, values: [4+848+32]});
const data = new DataView(buffer);
assert.equal(data.getUint32(0, true), 1);
assert.equal(data.getUint32(4, true), 4);
assert.equal(data.getUint16(4+548, true), '이'.charCodeAt(0));
assert.equal(data.getUint16(4+548+6, true), 0);
assert.equal(data.getUint8(4+848+15), 0);
assert.equal(data.getUint32(4+844,true), 4);
assert.equal((await get([{...adapter,operStatus:1}])).status,0);
assert.equal(data.getUint32(4+844,true), 1);

const host = createGuestNetwork({
  getAdaptersInfo(signal) {
    return new Promise(resolve => signal.addEventListener('abort', () => resolve([adapter])));
  }
});
const pending = request(host);
host.release(1);
assert.equal((await pending).status, 995);
host.release();
