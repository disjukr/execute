import assert from "node:assert/strict";
import { launchLocale } from "../browser/locale.ts";

const controller = new AbortController();
const select = (registry, requested) => launchLocale(requested, registry, controller.signal);
let reads = 0;
function provider(text, type = 1, languages = {}) {
  return {
    readValueChecksKey: true,
    readValue({hive, path, view}, name, signal) {
      reads++;
      assert.equal(view, 64);
      assert.equal(signal, controller.signal);
      if (name === "ACP") {
        assert.equal(hive, "HKEY_LOCAL_MACHINE");
        assert.equal(path, "SYSTEM\\CurrentControlSet\\Control\\Nls\\CodePage");
        return {type, bytes: Buffer.from(text, "utf16le")};
      }
      if (languages[name]) return {type: 1, bytes: Buffer.from(languages[name], "utf16le")};
    }
  };
}
const fallback = {locale: "ja_JP", user: 0x409, system: 0x409, ui: 0x409};
assert.deepEqual(await select(undefined), fallback);
assert.deepEqual(await select(provider("949"), "zh_CN"),
  {locale: "zh_CN", user: 0x804, system: 0x804, ui: 0x804});
assert.deepEqual(await select({...provider("949"), readValueChecksKey: false, hasKey: () => false}), fallback);
assert.equal(reads, 0);
for (const [page, locale, id] of [[932, "ja_JP", 0x411], [936, "zh_CN", 0x804], [949, "ko_KR", 0x412], [950, "zh_TW", 0x404]]) {
  assert.deepEqual(await select(provider(page + "\0")), {locale, user: id, system: id, ui: id});
}
assert.deepEqual(await select(provider("949", 1, {Default: "0412\0", Locale: "00000411", InstallLanguage: "0409"})),
  {locale: "ko_KR", user: 0x411, system: 0x412, ui: 0x409});
assert.equal((await select({...provider("949"), readValueChecksKey: false, hasKey: () => true})).locale, "ko_KR");
assert.deepEqual(await select(provider("1252", 1, {Locale: "00001000", Default: "xx", InstallLanguage: "0400"})), fallback);
assert.deepEqual(await select(provider("949\0hidden")), fallback);
assert.deepEqual(await select(provider("949", 3)), fallback);
assert.deepEqual(await select({hasKey() { throw Error("offline"); }}), fallback);
controller.abort();
await assert.rejects(select(provider("949")), {name: "AbortError"});
