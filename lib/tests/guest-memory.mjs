import assert from 'node:assert/strict';

export function checkGuestMemory(module) {
  const browser = {
    memory: new WebAssembly.Memory({ address: 'i64', initial: 256n, maximum: 262144n, shared: true }),
  };
  for (const { name, kind } of WebAssembly.Module.imports(module)) {
    if (kind === 'function') browser[name] = () => { throw Error(name); };
  }
  const core = new WebAssembly.Instance(module, { browser }).exports;
  core.initializeProcessMemory();
  core.init(0x140000000n, 0x140001000n, 32, 36);
  core.commandBuffer();

  // Exercise both sides of the one-page fast path in disposable startup RAM.
  const page = 4096n, base = core.imageNameVA();
  for (const offset of [-9n, -8n, -7n, -1n, 0n]) {
    const src = base + page + offset, dst = src + 2n * page;
    core.memset(src - 1n, 0x5a, 10n);
    core.scatter(src, 0n, 8, 0x1122334455667788n);
    core.memcpy(dst, src, 8n);
    assert.equal(core.gather(dst, 0n, 8), 0x1122334455667788n);
    assert.equal(core.gather(src - 1n, 0n, 1), 90n);
    assert.equal(core.gather(src + 8n, 0n, 1), 90n);
  }

  // A fault on the second page must leave even the writable prefix untouched.
  let guard = base;
  while (guard < base + 256n * page && core.guestCanRead(guard, 1n)) guard += page;
  assert.equal(core.guestCanRead(guard, 1n), 0);
  // Startup memory is mapped contiguously. A failed optional view must
  // not fault, grant partial access, or alias the first page on overflow.
  assert.equal(core.linearRead(base+3n,page*2n),core.guestSpan(base,3n,page*2n,1));
  assert.equal(core.linearRead(guard-8n,9n),0n);
  assert.equal(core.linearRead(0xffffffffffffffffn,2n),0n);
  assert.equal(core.linearRead(base,0n),0n);
  if (core.testRaster) checkRaster(core, base, guard);
  core.memset(guard - 8n, 0x22, 8n);
  for (const operation of [
    () => core.memset(guard - 4n, 0, 5n),
    () => core.scatter(guard - 4n, 0n, 8, 0n),
    () => core.memcpy(guard - 4n, base, 6n),
    () => core.memcpy(guard - 8n, guard - 2n, 6n),
  ]) {
    assert.throws(operation, /^Error: fault$/);
    assert.equal(core.gather(guard - 8n, 0n, 8), 0x2222222222222222n);
  }
}

function checkRaster(core, base, guard) {
  const bits = base + 4092n, packet = base + 8192n;
  const put = (offset, value, width = 4) => core.scatter(packet, BigInt(offset), width, BigInt(value));
  const pixel = (n) => core.gather(bits, BigInt(4*n), 4);
  core.memset(packet, 0, 160n);
  put(0, bits, 8);
  put(8, 2);
  put(12, 0xff806040);
  put(16, 255);
  assert.equal(core.testRaster(2, packet), 1);
  assert.equal(pixel(0), 0xff806040n);
  assert.equal(pixel(1), pixel(0));

  // Copy, swapping red/blue, and reject an unreadable second row before
  // writing the first. The two source pixels straddle a page boundary.
  put(0, bits + 8n, 8);
  put(8, bits, 8);
  put(16, 4); put(20, 4); put(24, 1); put(28, 2); put(32, 1);
  assert.equal(core.testRaster(3, packet), 1);
  assert.equal(pixel(2), 0xff406080n);
  assert.equal(pixel(3), pixel(2));
  put(8, guard - 4n, 8);
  assert.equal(core.testRaster(3, packet), 0);
  assert.equal(pixel(2), 0xff406080n);

  core.memset(packet, 0, 160n);
  put(0, bits, 8);
  put(8, 2); put(12, 2); put(16, 1);
  put(56, 2); put(60, 2);
  put(84, 0x40000000); put(108, 0x40000000); // (0,0), (2,0), (0,2)
  for (const offset of [80, 100, 120]) put(offset, 0xff112233);
  assert.equal(core.testRaster(1, packet), 1);
  assert.equal(pixel(0), 0xff332211n);
  assert.equal(pixel(1), 0xff806040n);
  put(56, 3);
  assert.equal(core.testRaster(1, packet), 0);

  // The second triangle must be validated before the first pixel changes.
  core.memset(packet+64n,0,400n);
  put(56,2);
  put(64,packet+160n,8); put(72,packet+320n,8);
  put(80,4); put(84,6); put(88,2); put(92,-1);
  put(100,0x3f800000); put(104,0x3f800000);
  for (let i=0;i<4;i++) {
    const off=160+i*32;
    put(off,i&1 ? 0x3f800000 : 0xbf800000);
    put(off+4,i&2 ? 0xbf800000 : 0x3f800000);
    put(off+8,0x3f800000);
    put(off+12,0xffabcdef);
  }
  for (const width of [2,4]) {
    core.memset(bits,0,16n);
    put(88,width);
    [1,2,3,3,2,5].forEach((v,i)=>put(320+i*width,v,width));
    assert.equal(core.testRaster(4,packet),0);
    assert.equal(pixel(0),0n);
    put(320+5*width,4,width);
    assert.equal(core.testRaster(4,packet),1);
    for (let i=0;i<4;i++) assert.equal(pixel(i),0xffefcdabn);
  }
}
