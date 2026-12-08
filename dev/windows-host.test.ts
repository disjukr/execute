import assert from "node:assert/strict";
import type { IncomingMessage } from "node:http";
import { test } from "node:test";
import { authorized, drivePath, extractApiSet, registryPathInRoot } from "./windows-host.ts";

test("Windows paths keep real drive roots and reject devices, traversal, UNC, and alternate streams", () => {
  assert.equal(drivePath("c:/Windows/System32/kernel32.dll"), "c:\\Windows\\System32\\kernel32.dll");
  for (const path of ["C:relative", "\\\\server\\share", "\\\\?\\C:\\x", "C:\\x:stream",
    "C:\\NUL.txt", "C:\\COM¹", "C:\\foo\\..\\bar", "C:\\name. ", "C:\\bad\0"])
    assert.throws(() => drivePath(path), { status: 400 }, path);
});

test("localhost requires both the exact origin and the session token", () => {
  const token = Buffer.from("Bearer secret-test-token");
  const base = { host: "127.0.0.1:5173", origin: "http://127.0.0.1:5173", authorization: token.toString() };
  const req = (headers = base, remoteAddress = "127.0.0.1", method = "POST") =>
    ({ headers, socket: { remoteAddress }, method }) as IncomingMessage;
  assert.ok(authorized(req(), token));
  assert.ok(!authorized(req({ ...base, host: "attacker.invalid:5173", origin: "http://attacker.invalid:5173" }), token));
  assert.ok(!authorized(req({ ...base, origin: "https://other.invalid" }), token));
  assert.ok(!authorized(req({ ...base, authorization: "" }), token));
  assert.ok(!authorized(req(base, "192.0.2.1"), token));
  assert.ok(!authorized(req(base, "127.0.0.1", "GET"), token));
});

test("the PE API-set reader returns only the namespace, not the entire section or DLL", () => {
  const image = Buffer.alloc(512);
  const pe = 64, section = pe + 24, raw = 256;
  image.writeUInt16LE(0x5a4d);
  image.writeUInt32LE(pe, 0x3c);
  image.writeUInt32LE(0x4550, pe);
  image.writeUInt16LE(1, pe + 6);
  image.write(".apiset", section);
  image.writeUInt32LE(128, section + 16);
  image.writeUInt32LE(raw, section + 20);
  image.writeUInt32LE(6, raw);
  image.writeUInt32LE(48, raw + 4);
  const namespace = extractApiSet(image);
  assert.equal(namespace.length, 48);
  assert.equal(namespace.readUInt32LE(0), 6);
  image.writeUInt32LE(129, raw + 4);
  assert.throws(() => extractApiSet(image), /Invalid Windows API set namespace/);
});


test("registry writes cannot escape the selected subkey or use a lookalike prefix", () => {
  const root = "Software\\Execute";
  assert.ok(registryPathInRoot("software\\EXECUTE", root));
  assert.ok(registryPathInRoot(root + "\\Nested", root));
  for (const key of ["Software", root + "Other", root + "\\..\\Other", root + "\\", ""])
    assert.ok(!registryPathInRoot(key, root), key);
});

test("the Wine overlay only exposes explicit guest GUI DLL paths", async () => {
  const { wineGuiDllPath, wineGuiNameFromPath } = await import("./windows-host-wine.ts");
  assert.equal(wineGuiNameFromPath(wineGuiDllPath("USER32.DLL")!), "user32.dll");
  assert.equal(wineGuiNameFromPath("c:/executewinegui/WIN32U.dll"), "win32u.dll");
  assert.equal(wineGuiNameFromPath(wineGuiDllPath("DWMAPI.DLL")!), "dwmapi.dll");
  assert.equal(wineGuiNameFromPath(wineGuiDllPath("SHELL32.DLL")!), "shell32.dll");
  for (const path of ["C:\\Windows\\System32\\user32.dll", "C:\\ExecuteWineGui\\..\\user32.dll", "C:\\ExecuteWineGui\\user32.dll:stream", "C:\\ExecuteWineGui\\ntdll.dll"])
    assert.equal(wineGuiNameFromPath(path), undefined);
});
