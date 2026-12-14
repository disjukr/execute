import assert from "node:assert/strict";
import test from "node:test";
import { guestFiles } from "../lib/browser/guest-files.ts";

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
