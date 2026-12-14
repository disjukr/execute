import assert from "node:assert/strict";
import test from "node:test";
import { withAppSdkDispatcher } from "../lib/browser/package-dispatcher.ts";

test("Calculator selects a registered x64 dispatcher without changing unrelated package searches", async () => {
  const names = ["2.6.0.0_x64", "2.4.0.0_x64", "2.5.0.0_x64", "2.5.1.0_x86", "2.5.2.0_x64"]
    .map(suffix => "Microsoft.WindowsAppRuntime.2_" + suffix + "__8wekyb3d8bbwe");
  const root = name => "C:\\Program Files\\WindowsApps\\" + name;
  const registry = {
    enumerateKey({path}, index) {
      return {name: path.endsWith("\\a7") ? String(index) : "a7"};
    },
    queryKeyInfo() { return {subkeyCount: names.length}; },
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
  const result = await withAppSdkDispatcher(registry, original, new AbortController().signal);
  assert.equal(result.useAppSdkDispatcher, true);
  for (const name of ["coremessagingxp.dll", "microsoft.internal.frameworkudk.dll"]) {
    assert.deepEqual(await result.packageCandidates({name}), [
      ...[2,1,0].map(i => root(names[i]) + "\\" + name), ...original.packageCandidates({name}),
    ]);
  }
  assert.deepEqual(await result.packageCandidates({name:"other.dll"}), ["C:\\App\\other.dll"]);
});
