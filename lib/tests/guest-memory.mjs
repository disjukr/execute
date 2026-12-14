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
