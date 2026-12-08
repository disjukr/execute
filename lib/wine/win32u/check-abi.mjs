import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { readWineWin32uAmd64Table, readWineWin32uArguments } from "./abi.mjs";

const path = new URL("../../../vendor/wine/dlls/win32u/win32syscalls.h", import.meta.url);
const table = readWineWin32uAmd64Table(readFileSync(path, "utf8"));
assert.ok(table.size > 1000);
assert.deepEqual(table.get("NtUserCreateWindowEx"), { number: 0x136b, argumentSlots: 17 });
assert.deepEqual(table.get("NtGdiGetRegionData"), { number: 0x121d, argumentSlots: 3 });
assert.deepEqual(table.get("NtUserGetMessage"), { number: 0x141b, argumentSlots: 4 });

const stack = 0x100000120n;
const seen = [];
const expected = Array.from({length: 17}, (_, i) => 0x1000000000000000n + BigInt(i));
const args = readWineWin32uArguments(17, ...expected.slice(0, 4), stack, address => {
  seen.push(address);
  return expected[4 + Number((address-stack-0x28n)/8n)];
});
assert.deepEqual(args, expected);
assert.equal(seen[0], stack + 0x28n);
assert.equal(seen.at(-1), stack + 0x88n);
assert.deepEqual(readWineWin32uArguments(3, ...expected.slice(0, 4), stack,
  () => assert.fail("Register-only call read the stack")), expected.slice(0, 3));
console.log("Pinned Wine Win32u AMD64 service table and 17-slot guest syscall layout verified");

if (process.argv[2]) {
  // Optional verification against the exact PE, not just its generated header.
  const {execFileSync}=await import("node:child_process");
  const disassembly = execFileSync(process.env.OBJDUMP || "objdump", ["-d", process.argv[2]],
    {encoding:"utf8", maxBuffer:24*1024*1024});
  let exact = 0;
  const checks = new Set(["NtUserCreateWindowEx","NtGdiGetRegionData","NtUserGetMessage"]);
  for (const stub of disassembly.matchAll(/^[0-9a-f]+ <(\w+)>:\n[^\n]*\bmov\s+%rcx,%r10\s*\n[^\n]*\bmov\s+\$(0x[0-9a-f]+),%eax/gm)) {
    const [, name, encoded] = stub;
    if (!table.has(name)) continue;
    assert.equal(Number(encoded), table.get(name).number, name);
    checks.delete(name);
    exact++;
  }
  assert.deepEqual([...checks], [], "Expected pinned AMD64 exports in disassembly");
  console.log(`Verified the encoded service number of ${exact} pinned Wine PE stubs`);
}
