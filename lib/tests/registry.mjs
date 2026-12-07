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
