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
  const files = guestFiles({
    probeRead: () => 5,
    readFile: () => new Blob(["saved"]),
    readRange(_path, offset, count) {
      ranges.push([offset, count]);
      if (count === 99) return new ArrayBuffer(100);
      return new TextEncoder().encode("fresh".slice(offset, offset + count)).buffer;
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
  assert.equal(await read(await open(1), 5), "saved");
  assert.deepEqual(ranges, [[0,2], [4,1], [2,99], [2,8], [5,2]]);
  files.release();
});
