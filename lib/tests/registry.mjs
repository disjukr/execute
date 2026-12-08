import assert from "node:assert/strict";
import { guestRegistry } from "../browser/registry.ts";

const controller = new AbortController();
let settle;
const queried = [];
const registry = guestRegistry({
  hasKey: () => true,
  readValue(key, name, signal) {
    assert.equal(signal, controller.signal);
    queried.push({ key, name });
    if (name === "wait") return new Promise(resolve => { settle = resolve; });
    return { type: 1, bytes: Uint8Array.of(65, 0, 0, 0) };
  },
}, controller.signal);
const open = await registry.request(1, {
  op: "registryOpen", handle: 0x80000001, path: "Example", access: 1,
});
assert.equal(open.status, 0);
const handle = open.values[0];
const request = { op: "registryQuery", handle, name: "", capacity: 0 };
assert.equal((await registry.request(2, request)).status, 6);
assert.deepEqual(await registry.request(1, request), { status: 0, values: [1, 4] });
assert.deepEqual(queried, [{ key: { hive: "HKEY_CURRENT_USER", path: "Example", view: 64 }, name: "" }]);
const waiting = registry.request(1, { ...request, name: "wait" });
registry.release(1);
settle({ type: 4, bytes: Uint8Array.of(1, 0, 0, 0) });
assert.equal((await waiting).status, 5);
assert.equal((await registry.request(1, request)).status, 6);
controller.abort();
assert.equal((await registry.request(1, { ...request, handle: 0x80000001 })).status, 5);
console.log("Registry default values, handle isolation, and teardown checks passed");


const events = [];
const writable = guestRegistry({
  hasKey: () => true,
  readValue: (_key, name) => events.find(entry => entry.name === name)?.value,
  writeValue: (key, name, value) => { events.push({ key, name, value }); },
}, new AbortController().signal);
const write = { op: "registryWrite", handle, name: "", type: 3, bytes: Uint8Array.of(0, 255, 5) };
const queryOnly = await writable.request(2, { op: "registryOpen", handle: 0x80000001, path: "Demo", access: 1 });
assert.equal((await writable.request(2, { ...write, handle: queryOnly.values[0] })).status, 5);
const writer = await writable.request(1, { op: "registryOpen", handle: 0x80000001, path: "Demo", access: 0x2001f | 0x200 });
assert.equal(writer.status, 0);
assert.equal((await writable.request(2, { ...write, handle: writer.values[0] })).status, 6);
assert.equal((await writable.request(1, { ...write, handle: writer.values[0], bytes: new Uint8Array(65537) })).status, 223);
assert.equal((await writable.request(1, { ...write, handle: writer.values[0] })).status, 0);
assert.deepEqual(events, [{ key: { hive: "HKEY_CURRENT_USER", path: "Demo", view: 32 },
  name: "", value: { type: 3, bytes: Uint8Array.of(0, 255, 5) } }]);
assert.deepEqual(await writable.request(1, { ...request, handle: writer.values[0] }), { status: 0, values: [3, 3] });

const readOnly = guestRegistry({ hasKey: () => true, readValue: () => undefined }, new AbortController().signal);
assert.equal((await readOnly.request(1, { op: "registryOpen", handle: 0x80000001, path: "Demo", access: 2 })).status, 5);
assert.equal((await readOnly.request(1, { ...write, handle: 0x80000001 })).status, 5);
console.log("Registry write authorization, view, size and raw data tests passed");
