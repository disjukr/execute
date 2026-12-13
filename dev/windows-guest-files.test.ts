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
