import assert from "node:assert/strict";
import type { IncomingMessage } from "node:http";
import { test } from "node:test";
import { guestScheme } from "./windows-protocol.ts";
import { authorized, drivePath, extractApiSet, registryPathInRoot } from "./windows-host.ts";
import { guestApiSet as prepareGuestSchema } from "../lib/browser/api-set-schema.js";

test("guest protocol lookup accepts bare schemes independently of the launcher", () => {
  assert.equal(guestScheme("Vendor.Editor+preview-2:"), "vendor.editor+preview-2");
  assert.equal(guestScheme("custom:"), "custom");
  for (const value of [undefined, 42, "C:", "C:\\app.exe", "a://", "url", "app:\0", "url: arg",
    "file:///C:/data", "example://site", "1st:", "bad name:", "a".repeat(2048) + ":"]) {
    assert.equal(guestScheme(value), undefined);
  }
});

const guestApiSet = (schema: Buffer) => Buffer.from(prepareGuestSchema(schema));

test("package runtime uses Wine's host without changing shared API-set values", () => {
  const name = "api-ms-win-appmodel-runtime-l1-1-7";
  const original = Buffer.alloc(240);
  const put = (offset: number, ...fields: number[]) =>
    fields.forEach((field, i) => original.writeUInt32LE(field, offset + 4 * i));
  const hashLength = name.lastIndexOf("-");
  const hash = [...name.slice(0, hashLength)].reduce((v, c) => (Math.imul(v, 31) + c.charCodeAt(0)) >>> 0, 0);
  put(0, 6, original.length, 0, 1, 28, 52, 31);
  put(28, 0, 100, name.length * 2, hashLength * 2, 60, 2);
  put(52, hash, 0);
  put(60, 0, 0, 0, 180, 36);
  put(80, 0, 216, 14, 180, 36);
  original.write(name, 100, "utf16le");
  original.write("kernel.appcore.dll", 180, "utf16le");
  original.write("app.dll", 216, "utf16le");
  const result = guestApiSet(original);
  const values = result.readUInt32LE(44);
  assert.equal(result.toString("utf16le", result.readUInt32LE(values + 12)), "kernelbase.dll");
  assert.equal(result.readUInt32LE(values + 32), 180);
  assert.deepEqual(result.subarray(60, 240), original.subarray(60));
  assert.equal(original.readUInt32LE(44), 60);
  assert.deepEqual(guestApiSet(result), result);

  // A host or a package may have supplied a different default provider.
  const custom = Buffer.from(original);
  custom.write("custom.appcore.dll", 180, "utf16le");
  const scoped = Buffer.concat([Buffer.from([0]), custom, Buffer.from([0])]);
  assert.deepEqual(guestApiSet(scoped.subarray(1, 1 + custom.length)), custom);
  const full = Buffer.alloc(1024 * 1024);
  original.copy(full);
  full.writeUInt32LE(full.length, 4);
  assert.throws(() => guestApiSet(full), /exceeds 1 MiB/);
  const bad = Buffer.from(original);
  bad.writeUInt32LE(244, 44);
  assert.throws(() => guestApiSet(bad), /Invalid API set schema/);
});

for (const [name,provider,guest] of [
  ["ext-ms-win-gdi-internal-uap-init-l1-1-0","gdi32full.dll","gdi32.dll"],
  ["ext-ms-win-usp10-l1-1-0","gdi32full.dll","gdi32.dll"],
  ["ext-ms-win-shell32-shellfolders-l1-1-1","windows.storage.dll","shell32.dll"],
]) test(`${name} uses ${guest} and preserves importer overrides`, () => {
  const original = Buffer.alloc(248);
  const put = (offset: number, ...fields: number[]) =>
    fields.forEach((field, i) => original.writeUInt32LE(field, offset + 4 * i));
  const hashLength = name.lastIndexOf("-");
  const hash = [...name.slice(0, hashLength)].reduce((v, c) => (Math.imul(v, 31) + c.charCodeAt(0)) >>> 0, 0);
  put(0, 6, original.length, 0, 1, 28, 52, 31);
  put(28, 0, 100, name.length * 2, hashLength * 2, 60, 2);
  put(52, hash, 0);
  put(60, 0, 0, 0, 184, provider.length*2);
  put(80, 0, 224, 14, 184, provider.length*2);
  original.write(name, 100, "utf16le");
  original.write(provider, 184, "utf16le");
  original.write("app.dll", 224, "utf16le");
  const result = guestApiSet(original);
  const values = result.readUInt32LE(44);
  const target = result.readUInt32LE(values + 12);
  assert.equal(result.toString("utf16le", target, target + result.readUInt32LE(values + 16)), guest);
  assert.equal(result.readUInt32LE(values + 32), 184);
  assert.deepEqual(result.subarray(60, 248), original.subarray(60));
  assert.equal(original.readUInt32LE(44), 60);
  assert.deepEqual(guestApiSet(result), result);
});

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
