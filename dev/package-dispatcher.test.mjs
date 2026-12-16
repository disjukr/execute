import assert from "node:assert/strict";
import test from "node:test";
import { withAppSdkDispatcher } from "../lib/browser/package-dispatcher.ts";

const pkg = {
  packageFamilyName: "Example.Notes_123456789abcd",
  packageFullName: "Example.Notes_1.0.0.0_x64__123456789abcd",
  executablePath: "E:\\Apps\\Notes\\Tools\\Editor.exe",
};
const request = name => ({ name, executablePath: pkg.executablePath.toUpperCase() });
const signal = new AbortController().signal;

test("a package resolves registered x64 dispatchers on first use, after its own candidates", async () => {
  const names = ["2.6.0.0_x64", "2.4.0.0_x64", "2.5.0.0_x64", "2.5.1.0_x86", "2.5.2.0_x64"]
    .map(suffix => "Microsoft.WindowsAppRuntime.2_" + suffix + "__8wekyb3d8bbwe");
  const root = name => "C:\\Program Files\\WindowsApps\\" + name;
  let queries = 0;
  const registry = {
    enumerateKey({path}, index) {
      return {name: path.endsWith("\\a7") ? String(index) : "a7"};
    },
    queryKeyInfo() { queries++; return {subkeyCount: names.length}; },
    readValue({path, hive}, value) {
      const leaf = path.split("\\").at(-1);
      if (value === "PackageRootFolder") {
        assert.equal(hive, "HKEY_CURRENT_USER");
        if (leaf === names[4]) return;
      }
      const text = value === "PackageFullName" ? names[Number(leaf)] : root(leaf);
      return {type:1, bytes:Buffer.from(text + "\0","utf16le")};
    },
  };
  const original = {packageCandidates: ({name}) => ["C:\\App\\" + name]};
  const result = withAppSdkDispatcher(pkg, registry, original, signal);
  assert.equal(result.useAppSdkDispatcher, true);
  const child = { name: "coremessagingxp.dll", executablePath: "C:\\Child.exe" };
  for (const req of [request("other.dll"), child])
    assert.deepEqual(await result.packageCandidates(req), original.packageCandidates(req));
  assert.equal(queries, 0);
  await Promise.all(["coremessagingxp.dll", "microsoft.internal.frameworkudk.dll"].map(async name => {
    const req = request(name);
    assert.deepEqual(await result.packageCandidates(req), [
      ...original.packageCandidates(req), ...[2,1,0].map(i => root(names[i]) + "\\" + name),
    ]);
  }));
  assert.equal(queries, 1);
});

test("declared App SDK, explicit options and launches without package data do not query the registry", async () => {
  const original = {packageCandidates: ({name}) => ["E:\\Runtime\\" + name]};
  const registry = { enumerateKey: assert.fail, queryKeyInfo: assert.fail };
  const fullName = "Microsoft.WindowsAppRuntime.2_2.7.2.0_x64__8wekyb3d8bbwe";
  const app = { ...pkg, packageDirectories: [{fullName, path:"E:\\Runtime"}] };
  const result = withAppSdkDispatcher(app, registry, original, signal);
  assert.equal(result.useAppSdkDispatcher, true);
  const req = request("coremessagingxp.dll");
  assert.deepEqual(await result.packageCandidates(req), original.packageCandidates(req));
  assert.equal(withAppSdkDispatcher(undefined, registry, original, signal), original);
  assert.equal(withAppSdkDispatcher(pkg, {}, original, signal), original);
  assert.equal(withAppSdkDispatcher(pkg, registry, result, signal), result);
});

test("aborted lookups and unavailable registrations never add a path", async () => {
  const registry = { enumerateKey() {}, queryKeyInfo: assert.fail };
  const req = request("coremessagingxp.dll");
  const result = withAppSdkDispatcher(pkg, registry, undefined, signal);
  assert.deepEqual(await result.packageCandidates(req), []);
  const stopped = withAppSdkDispatcher(pkg, registry, undefined, AbortSignal.abort());
  await assert.rejects(stopped.packageCandidates(req), { name: "AbortError" });
});
