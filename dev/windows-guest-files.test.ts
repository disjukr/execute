import assert from "node:assert/strict";
import test from "node:test";
import { guestFiles } from "../lib/browser/guest-files.ts";
import { readBytes } from "../lib/browser/file-system.ts";

test("the broker takes fresh Blob buffers and leaves provider-owned views intact", async () => {
  const backing = Uint8Array.of(1, 2, 3, 4);
  const blob = new Blob([backing.subarray(1, 3)]);
  for (const file of [blob, backing.subarray(1, 3), undefined]) {
    const transfer: ArrayBuffer[] = [];
    const bytes = await readBytes({readFile: () => file}, "C:\\runtime.dll", transfer);
    assert.equal(transfer.length, file === blob ? 1 : 0);
    const received = structuredClone(bytes, {transfer});
    assert.deepEqual(received, file ? Uint8Array.of(2, 3) : undefined);
    if (file === blob) assert.equal(bytes!.byteLength, 0);
    received?.fill(0);
    assert.deepEqual(backing, Uint8Array.of(1, 2, 3, 4));
  }
  assert.deepEqual(new Uint8Array(await blob.arrayBuffer()), Uint8Array.of(2, 3));
});

test("immutable reads reuse an exclusive open, but never a previous handle or shared writer", async () => {
  let reads = 0;
  const files = guestFiles({ readFile() { return new Blob([String(++reads)]); } });
  const open = async (share: number) => {
    const reply = await files.request(1, {
      op: "fileOpen", path: "C:\\data", access: 0x80000000, mode: 3, share,
    });
    assert.equal(reply.status, 0);
    return reply.values![0];
  };
  const read = async (handle: number) => new TextDecoder().decode(
    (await files.request(1, {op:"fileBeginRead", handle, count:1, offset:0})).bytes);
  const first = await open(1);
  assert.equal(await read(first), "1");
  assert.equal(await read(first), "1");
  await files.request(1, {op:"fileClose", handle:first});
  const second = await open(3);
  assert.equal(await read(second), "3");
  assert.equal(await read(second), "4");
  files.release();
});

test("overlapping immutable opens share bytes within a process and verify each new open", async () => {
  let reads = 0, probes = 0, contents = "ab";
  const fs = {
    readFile() { ++reads; return new Blob([contents]); },
    probeRead() {
      ++probes;
      if (contents === "denied") throw new Error("denied");
      return contents ? contents.length : undefined;
    },
  };
  const files = guestFiles(fs), other = guestFiles(fs);
  const open = (pid = 1, session = files, path = "C:\\test.dll") => session.request(pid, {
    op: "fileOpen", path, access: 0x80000000, mode: 3, share: 1,
  });
  const read = async (handle: number) => new TextDecoder().decode(
    (await files.request(1, {op:"fileBeginRead", handle, count:1})).bytes);
  const first = (await open()).values![0];
  const second = (await open(1, files, "c:\\TEST.DLL")).values![0];
  assert.equal(await read(first), "a");
  assert.equal(await read(second), "a");
  assert.equal(await read(first), "b");
  assert.deepEqual([reads,probes], [1,1]);
  await files.request(1, {op:"fileClose", handle:first});
  contents = "denied";
  assert.equal((await open()).status, 5);
  contents = "";
  assert.equal((await open()).status, 2);
  contents = "xyz";
  const third = (await open()).values![0];
  assert.equal(await read(third), "x");
  assert.equal(await read(second), "b");
  assert.deepEqual([reads,probes], [2,4]);
  assert.equal((await open(2)).status, 0);
  assert.equal((await open(1,other)).status, 0);
  assert.deepEqual([reads,probes], [4,4]);
  await files.request(1, {op:"fileClose", handle:second});
  await files.request(1, {op:"fileClose", handle:third});
  contents = "def";
  assert.equal(await read((await open()).values![0]), "d");
  assert.equal(reads, 5);
  files.release();
  other.release();
});

test("metadata opens verify access without taking a content snapshot", async () => {
  let probes = 0, reads = 0;
  const files = guestFiles({
    probeRead(path) {
      probes++;
      if (path.endsWith("denied")) throw Error("access denied");
      if (path.endsWith("missing")) return;
      return 10_001_760;
    },
    readFile() { reads++; return new Blob(["data"]); },
  });
  const open = (path: string, access = 0x20000, share = 7) => files.request(1, {
    op: "fileOpen", path: "C:\\" + path, access, mode: 3, share,
  });
  assert.equal((await open("denied")).status, 5);
  assert.equal((await open("missing")).status, 2);
  for (const access of [0x20000, 0, 0x80, 0x100]) {
    const result = await open("runtime.dll", access, access ? 7 : 0);
    assert.equal(result.status, 0);
    const [handle, size] = result.values!;
    assert.equal(size, 10_001_760);
    assert.equal((await files.request(1, {op: "fileBeginRead", handle, count: 1})).status, 5);
    await files.request(1, {op: "fileClose", handle});
  }
  assert.equal(probes, 6);
  assert.equal(reads, 0);
  files.release();
});

test("shared opens verify access without downloading stale bytes", async () => {
  let probes = 0, reads = 0;
  const files = guestFiles({
    probeRead(path) {
      probes++;
      if (path.endsWith("denied")) throw Error("access denied");
      if (path.endsWith("missing")) return undefined;
      return 0;
    },
    readFile() { reads++; return new Blob(["changed"]); },
  });
  const open = (name: string, share = 3) => files.request(1, {
    op: "fileOpen", path: "C:\\" + name, access: 0x80000000, mode: 3, share,
  });
  assert.equal((await open("denied")).status, 5);
  assert.equal((await open("missing")).status, 2);
  const result = await open("empty");
  assert.equal(result.status, 0);
  assert.equal(result.values![1], 0);
  assert.equal(reads, 0);
  const reply = await files.request(1, { op: "fileBeginRead", handle: result.values![0], count: 7 });
  assert.equal(new TextDecoder().decode(reply.bytes), "changed");
  assert.equal((await open("exclusive", 1)).values![1], 7);
  assert.equal(reads, 2);
  assert.equal(probes, 3);
  files.release();
});

test("range reads preserve explicit offsets, cursor position, EOF and exclusive snapshots", async () => {
  const ranges: [number,number][] = [];
  let source = "fresh";
  const files = guestFiles({
    probeRead: () => 5,
    readFile: () => new Blob([source]),
    readRange(_path, offset, count) {
      ranges.push([offset, count]);
      if (count === 99) return new ArrayBuffer(100);
      return new TextEncoder().encode(source.slice(offset, offset + count)).buffer;
    },
  });
  const open = async (share: number) => (await files.request(1, {
    op: "fileOpen", path: "C:\\sample", access: 0x80000000, mode: 3, share,
  })).values![0];
  const read = async (handle: number, count: number, offset?: number) => {
    const reply = await files.request(1, {op: "fileBeginRead", handle, count, offset});
    assert.equal(reply.status, 0);
    return new TextDecoder().decode(reply.bytes);
  };
  const shared = await open(3);
  assert.equal(await read(shared, 2), "fr");
  assert.equal(await read(shared, 1, 4), "h");
  assert.equal((await files.request(1, {op: "fileBeginRead", handle: shared, count: 99})).status, 87);
  assert.equal(await read(shared, 8), "esh");
  assert.equal(await read(shared, 2), "");
  // A read-only open without FILE_SHARE_WRITE takes its immutable window
  // on first read. Subsequent reads must reuse those bytes.
  source = "saved";
  const exclusive = await open(1);
  assert.equal(await read(exclusive, 5), "saved");
  source = "later";
  assert.equal(await read(exclusive, 5, 0), "saved");
  assert.deepEqual(ranges, [[0,2], [4,1], [2,99], [2,8], [5,2], [0,5]]);
  files.release();
});

test("large read-only opens verify access and buffer only the active range", async () => {
  const size = 5_098_890;
  const fetched: [number, number][] = [];
  let allowed = true, marker = 42;
  const files = guestFiles({
    probeRead() { return allowed ? size : undefined; },
    readFile() { assert.fail("a range open must not fetch the whole archive"); },
    readRange(_path, at, count) {
      fetched.push([at, count]);
      return new Uint8Array(Math.max(0, Math.min(count, size - at))).fill(marker).buffer;
    },
  });
  const open = (pid = 1, share = 1) => files.request(pid, {
    op: "fileOpen", path: "C:\\archive", access: 0x80000000, mode: 3, share,
  });
  const read = async (handle: number, offset: number, count = 1, pid = 1) => {
    const result = await files.request(pid, {op: "fileBeginRead", handle, offset, count});
    assert.equal(result.status, 0);
    return result.bytes!;
  };
  const first = (await open()).values![0];
  assert.equal((await files.request(1, {op:"fileGetSize", handle:first})).values![0], size);
  assert.equal((await files.request(1, {op:"fileGetSize", handle:first, withLinkCount:true})).values![0], size);
  const stats = new SharedArrayBuffer(52);
  assert.equal((await files.request(1, {op:"fileHandleStat", handle:first, buffer:stats})).status, 0);
  assert.equal((await read(first, size + 10, 4)).length, 0);
  assert.deepEqual(fetched, []);
  const tail = await read(first, size - 1028, 1028);
  assert.equal(tail[1027], 42);
  structuredClone(tail, {transfer: [tail.buffer as ArrayBuffer]});
  assert.equal((await read(first, size - 20000))[0], 42);
  assert.deepEqual(fetched, [[size - 65536, 65536]]);
  allowed = false;
  assert.equal((await open()).status, 2);
  allowed = true;
  const second = (await open()).values![0];
  assert.equal((await read(second, size - 1, 3)).length, 1);
  assert.equal(fetched.length, 1);
  // Cached bytes are scoped to live, overlapping immutable handles within one process.
  marker = 77;
  const different = (await open(2)).values![0];
  assert.equal((await read(different, size - 1, 1, 2))[0], 77);
  assert.equal((await read(first, size - 1))[0], 42);
  const live = (await open(1, 3)).values![0];
  assert.equal((await read(live, size - 1))[0], 77);
  assert.deepEqual(fetched.at(-1), [size - 1, 1]);
  for (const handle of [first, second]) await files.request(1, {op:"fileClose", handle});
  const fresh = (await open()).values![0];
  assert.equal((await read(fresh, size - 1))[0], 77);
  assert.equal((await read(fresh, 8192, 131072)).length, 131072);
  assert.deepEqual(fetched.at(-1), [8192, 131072]);
  files.release();
});

test("remote read-ahead follows the shared cursor and yields to range locks", async () => {
  const size = 100000;
  const ranges: [number, number][] = [];
  let fail = false;
  const files = guestFiles({
    probeRead: () => size,
    readFile() { assert.fail("unexpected full read"); },
    readRange(_path, at, count) {
      ranges.push([at, count]);
      return new Uint8Array(fail ? count - 1 : count).fill(65).buffer;
    },
  });
  const open = async () => (await files.request(1, {
    op:"fileOpen", path:"C:\\remote", access:0x80000000, mode:3, share:1,
  })).values![0];
  const handle = await open(), other = await open();
  const cursor = new BigInt64Array(new SharedArrayBuffer(24));
  cursor[0] = -2n;
  const bytes = new Uint8Array(new SharedArrayBuffer(65536));
  const read = () => files.request(1, {op:"fileBeginRead", handle, count:8, readAhead:{cursor, bytes}});
  fail = true;
  assert.equal((await read()).status, 1237);
  assert.equal(cursor[0], -2n);
  fail = false;
  assert.equal((await read()).status, 0);
  assert.deepEqual([...cursor], [8n, 0n, 65536n]);
  assert.equal(bytes[12], 65);
  Atomics.store(cursor, 0, 12n);
  assert.equal((await files.request(1, {
    op:"fileRangeLock", handle:other, start:12n, length:1n, unlock:false,
  })).status, 0);
  assert.equal(cursor[0], -1n);
  assert.equal((await read()).status, 33);
  assert.equal((await files.request(1, {op:"fileGetPosition", handle})).values![0], 12);
  assert.deepEqual(ranges, [[0,65536], [0,65536]]);
  files.release();
});
