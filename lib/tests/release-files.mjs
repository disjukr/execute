import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import test from "node:test";
import { releaseChecksums } from "../release-files.js";

function sample(t) {
  const root = mkdtempSync(join(tmpdir(), "execute-package-test-"));
  t.after(() => rmSync(root, { recursive: true, force: true }));
  function put(name, content) {
    mkdirSync(dirname(join(root, name)), { recursive: true });
    writeFileSync(join(root, name), content);
  }
  put("package.json", "{}");
  put("README.md", "<!-- runtime-files -->\n| `sub/runtime.js`, `i386-demo.dll` | Test | test |\n<!-- /runtime-files -->");
  for (const fn of ["bin/copy-assets.js", "dist/index.js", "dist/style.css", "dist/types/index.d.ts",
                    "dist/assets/sub/runtime.js", "dist/licenses/LICENSE"]) put(fn, "example\n");
  const image = Buffer.alloc(128);
  image.write("MZ");
  image.writeUInt32LE(64, 60);
  image.write("PE", 64);
  image.writeUInt16LE(0x14c, 68);
  image.writeUInt16LE(0x10b, 88);
  put("dist/assets/i386-demo.dll", image);
  return { root, put, image };
}

test("copying over the old Vulkan runtime retires only its bundled translator", t => {
  const { root, put } = sample(t);
  const copier = join(root, "bin/copy-assets.js");
  copyFileSync(new URL("../bin/copy-assets.js", import.meta.url), copier);
  put("package.json", '{"type":"module"}');
  put("dist/licenses/Vulkan.txt", "vulkan-1.dll uses unkernel's vk/icd");
  const install = () => execFileSync(process.execPath, [copier, join(root, "web")], { windowsHide: true });
  put("web/kwvk-naga.wasm", "unrelated");
  install();
  assert.equal(readFileSync(join(root, "web/kwvk-naga.wasm"), "utf8"), "unrelated");
  put("web/licenses/Vulkan.txt", "vulkan-1.dll and kwvk-naga.wasm use unkernel's vk/icd and vk/naga");
  put("web/kwvk-naga.wasm", "obsolete");
  put("web/other.wasm", "keep");
  install();
  install();
  assert.equal(existsSync(join(root, "web/kwvk-naga.wasm")), false);
  assert.equal(readFileSync(join(root, "web/other.wasm"), "utf8"), "keep");
  assert.equal(readFileSync(join(root, "web/licenses/Vulkan.txt"), "utf8"), "vulkan-1.dll uses unkernel's vk/icd");
});

test("the archive and source tree yield the same sorted checksums", t => {
  const { root, put, image } = sample(t);
  const checksums = releaseChecksums(root);
  const lines = checksums.trimEnd().split("\n");
  const names = lines.map(line => line.slice(66));
  assert.deepEqual(names, names.toSorted());
  assert.equal(lines.length, 8);
  assert.ok(lines.includes(createHash("sha256").update(image).digest("hex") + " *dist/assets/i386-demo.dll"));
  put("dist/SHA256SUMS", checksums);
  assert.equal(releaseChecksums(root, true), checksums);
  put("dist/assets/sub/runtime.js", "changed");
  assert.notEqual(releaseChecksums(root, true), checksums);
  put("extra.js", "");
  assert.throws(() => releaseChecksums(root, true), /Unexpected file in npm package/);
});

test("runtime inventory and the built files must agree in both directions", t => {
  const { root, put } = sample(t);
  put("dist/assets/sub/extra.js", "");
  assert.throws(() => releaseChecksums(root), /Undocumented runtime asset: sub\/extra.js/);
  put("README.md", "<!-- runtime-files -->\n| `sub/runtime.js`, `i386-demo.dll`, `sub/extra.js`, `missing.dll` | Test | test |\n<!-- /runtime-files -->");
  assert.throws(() => releaseChecksums(root), /Missing runtime assets: missing.dll/);
});

test("reject bad PE headers, inconsistent machine types and install hooks", t => {
  const { root, put, image } = sample(t);
  put("dist/assets/i386-demo.dll", "example");
  assert.throws(() => releaseChecksums(root), /Invalid PE image/);
  image.writeUInt16LE(0x8664, 68);
  put("dist/assets/i386-demo.dll", image);
  assert.throws(() => releaseChecksums(root), /Unexpected PE architecture/);
  put("package.json", JSON.stringify({ scripts: { postinstall: "example" } }));
  assert.throws(() => releaseChecksums(root), /Unexpected installation hook/);
});
