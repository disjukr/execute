// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, globSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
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

test("Pulmu sources and the execution module retain their MIT headers", () => {
  const cwd = join(import.meta.dirname, "../..");
  const sources = globSync([
    "pulmu/**/*.{mbt,mbtp,mjs,js,wat}",
    "lib/process/pulmu-cpu.h", "lib/process/cpu.h", "dev/*pulmu*.mjs",
    "lib/tests/pulmu*.{mjs,ts,html}", "lib/tests/fixtures/pulmu*.{c,s}",
  ], { cwd, exclude: ["pulmu/_build/**", "pulmu/.mooncakes/**"] });
  assert.ok(sources.includes(join("pulmu", "x86", "flags", "flags.mbt")));
  const grant = readFileSync(join(cwd, "pulmu", "LICENSE"), "utf8").replaceAll("\r\n", "\n").trim();
  assert.ok(grant.startsWith("MIT License"));
  assert.ok(readFileSync(join(cwd, "LICENSE"), "utf8").replaceAll("\r\n", "\n").trim().endsWith(grant));
  assert.ok(sources.includes(join("pulmu", "tier0", "decoder", "decoder.wat")));
  for (const path of sources) {
    const text = readFileSync(join(cwd, path), "utf8");
    const tags = Array.from(text.matchAll(/SPDX-License-Identifier: (.+?)(?: \*\/| -->)?$/gm), m => m[1]);
    assert.deepEqual(tags, ["MIT"], path);
  }
});

test("releases carry the current notices, compiler worker and both embedded modules", t => {
  const { root, put, image } = sample(t);
  const empty = Buffer.from("0061736d01000000", "hex");
  function section(name, bytes) {
    const body = Buffer.concat([Buffer.from([name.length]), Buffer.from(name), bytes]);
    assert.ok(body.length < 128);
    return Buffer.concat([Buffer.from([0,body.length]),body]);
  }
  const process = "dist/assets/process.wasm";
  put(process, empty);
  const inventory = readFileSync(join(root, "README.md"), "utf8");
  put("README.md", inventory.replace("`i386-demo.dll`",
    "`i386-demo.dll`, `process.wasm`, `pulmu-compiler-worker.js`, `vulkan-1.dll`"));
  assert.throws(() => releaseChecksums(root), /Outdated notice: dist\/licenses\/LICENSE/);
  put("dist/licenses/LICENSE", readFileSync(new URL("../../LICENSE", import.meta.url)));
  assert.throws(() => releaseChecksums(root), /Missing notice: dist\/licenses\/Pulmu/);
  put("dist/licenses/Pulmu", readFileSync(new URL("../../pulmu/LICENSE", import.meta.url)));
  assert.throws(() => releaseChecksums(root), /Missing Pulmu compiler worker/);
  put("dist/assets/pulmu-compiler-worker.js", "/* worker */");
  image.writeUInt16LE(0x8664,68);
  image.writeUInt16LE(0x20b,88);
  put("dist/assets/vulkan-1.dll", image);
  assert.throws(() => releaseChecksums(root), /Missing notice: dist\/licenses\/Vulkan-ICD/);
  put("dist/licenses/Vulkan-ICD.txt", readFileSync(new URL("../../vendor/unkernel/LICENSE", import.meta.url)));
  assert.throws(() => releaseChecksums(root), /one embedded section: execute.pulmu/);
  put(process, Buffer.concat([empty,section("execute.pulmu",empty)]));
  assert.throws(() => releaseChecksums(root), /one embedded section: pulmu.execution/);
  const compiler = Buffer.concat([empty,section("pulmu.execution",empty)]);
  const part = section("execute.pulmu",compiler);
  put(process, Buffer.concat([empty,part,part]));
  assert.throws(() => releaseChecksums(root), /one embedded section: execute.pulmu/);
  put(process, Buffer.concat([empty,part]));
  assert.ok(releaseChecksums(root).includes(" *dist/assets/process.wasm"));
});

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

test("upgrades remove only the old standalone CPU, shards and its own notice", t => {
  const { root, put } = sample(t);
  const copier = join(root, "bin/copy-assets.js");
  copyFileSync(new URL("../bin/copy-assets.js", import.meta.url), copier);
  put("package.json", '{"type":"module"}');
  put("dist/licenses/LICENSE", "Execute licensing\nCurrent license");
  put("dist/licenses/Vulkan-ICD.txt", "Original ICD license");
  const install = () => execFileSync(process.execPath, [copier, join(root, "web")], { windowsHide: true });
  const old = ["pulmu.wasm", "pulmu-worker.js", "pulmu-icu-0.bin", "pulmu-icu-3-extra.bin", "licenses/kwemu"];
  const keep = ["pulmu-custom.bin", "pulmu-icu-4.bin", "other.wasm"];
  for (const file of [...old, ...keep]) put("web/"+file, "keep");
  install();
  for (const file of old) assert.ok(existsSync(join(root, "web", file)));
  put("web/licenses/LICENSE", "Execute licensing\npulmu.wasm combines the MIT-licensed Pulmu compiler with a decoder.");
  install();
  install();
  for (const file of old) assert.equal(existsSync(join(root, "web", file)), false);
  for (const file of keep) assert.equal(readFileSync(join(root, "web", file), "utf8"), "keep");
  assert.equal(readFileSync(join(root, "web/licenses/Vulkan-ICD.txt"), "utf8"), "Original ICD license");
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
