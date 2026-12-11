// Windows sharing and write offsets span independent process groups on one adapter.
import assert from "node:assert/strict";
import { guestFiles } from "../browser/guest-files.ts";

let contents;
let rejectWrite = false;
const fs = {
  readFile: () => contents,
  async writeFile(_, replacement) {
    await Promise.resolve();
    if (rejectWrite) throw Error("storage unavailable");
    contents = replacement;
  },
};
const first = guestFiles(fs),
  second = guestFiles(fs);
const open = (session, mode, access = 0xc0000000, share = 3) =>
  session.request(1, { op: "fileOpen", path: "C:\\save", access, share, mode });
const write = (session, handle, ...bytes) =>
  session.request(1, {
    op: "fileWrite",
    handle,
    bytes: Uint8Array.from(bytes),
  });

const created = await open(first, 1);
assert.equal(created.status, 0);
assert.equal((await open(second, 1)).status, 80);
assert.equal((await open(second, 3, 0x80000000, 0)).status, 32);
const handle = created.values[0];
assert.equal((await write(first, handle, 1, 2, 3)).status, 0);
rejectWrite = true;
assert.notEqual((await write(first, handle, 4)).status, 0);
rejectWrite = false;
await write(first, handle, 5);
assert.deepEqual([...contents], [1, 2, 3, 5]);
const a = await open(first, 3, 4),
  b = await open(second, 3, 4);
await Promise.all([
  write(first, a.values[0], 6),
  write(second, b.values[0], 7),
]);
assert.deepEqual([...contents], [1, 2, 3, 5, 6, 7]);
const truncator = (await open(second, 3)).values[0];
await second.request(1, { op: "fileBeginRead", handle: truncator, count: 2 });
assert.deepEqual((await second.request(1, { op: "fileGetPosition", handle: truncator })).values, [2,0]);
const setEof = (handle, length) => second.request(1, { op: "fileSetEof", handle, length });
assert.equal((await setEof(b.values[0], 2)).status, 5); // Append-only handle
assert.equal((await setEof(truncator, 2)).status, 0);
assert.deepEqual([...contents], [1,2]);
rejectWrite = true;
assert.equal((await setEof(truncator, 1)).status, 5);
rejectWrite = false;
assert.deepEqual([...contents], [1,2]);
assert.equal((await setEof(truncator, 5)).status, 0);
assert.deepEqual([...contents], [1,2,0,0,0]);
const seek = (length) => second.request(1, { op: "fileSetPosition", handle: truncator, length });
assert.deepEqual((await second.request(1, { op: "fileGetSize", handle: truncator })).values, [5,0]);
assert.equal((await seek(0x100000003)).status, 0);
assert.deepEqual((await second.request(1, { op: "fileGetPosition", handle: truncator })).values, [3,1]);
assert.equal((await second.request(1, { op: "fileBeginRead", handle: truncator, count: 1 })).bytes.length, 0);
assert.equal((await seek(-1)).status, 87);
assert.equal((await seek(2)).status, 0);
assert.deepEqual((await second.request(1, { op: "fileGetPosition", handle: truncator })).values, [2,0]);
assert.equal((await second.request(2, { op: "fileSetEof", handle: truncator, length: 0 })).status, 6);
first.release();
second.release();
const next = guestFiles(fs);
assert.equal((await open(next, 5, 0x40000000, 0)).status, 0);
assert.equal(contents.length, 0);
next.release();
const readOnly = guestFiles({ readFile: fs.readFile });
assert.equal((await open(readOnly, 3)).status, 5);
console.log(
  "Host write rejection, concurrent append, sharing, and truncate checks passed",
);
