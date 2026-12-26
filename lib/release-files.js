// SPDX-License-Identifier: MIT
// The release workflow runs this against both the build and the unpacked npm
// tarball. Read files as data only. Never load a guest image on the build host.
import { createHash } from "node:crypto";
import { lstatSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";

const sums = "dist/SHA256SUMS";
const assets = "dist/assets/";

function filesUnder(root, path) {
  const absolute = join(root, path);
  const stat = lstatSync(absolute);
  if (stat.isFile()) return [path];
  if (!stat.isDirectory()) throw Error("Unexpected file type in package: " + path);
  return readdirSync(absolute).flatMap(name => {
    if (!/^[a-z0-9_.-]+$/i.test(name)) throw Error("Unexpected filename: " + name);
    return filesUnder(root, path ? path + "/" + name : name);
  });
}

function documentedAssets(readme) {
  const table = readme.match(/<!-- runtime-files -->([\s\S]+?)<!-- \/runtime-files -->/);
  if (!table) throw Error("Missing runtime file inventory in README.md");
  const files = new Set();
  for (const row of table[1].split(/\r?\n/)) {
    if (!row.startsWith("| `")) continue;
    const [_, names, purpose, source] = row.split("|");
    if (!purpose?.trim() || !source?.trim()) throw Error("Incomplete runtime entry: " + row);
    for (const [, name] of names.matchAll(/`([^`]+)`/g)) {
      if (files.has(name)) throw Error("Duplicate runtime entry: " + name);
      files.add(name);
    }
  }
  return files;
}

function checkImage(name, bytes) {
  if (name.endsWith(".wasm")) {
    if (bytes.length < 8 || bytes.readUInt32LE() !== 0x6d736100) throw Error("Invalid WebAssembly image: " + name);
    if (name === "process.wasm") {
      // Validate the complete chain without instantiating any module.
      let module = new WebAssembly.Module(bytes);
      for (const tag of ["execute.pulmu", "pulmu.execution"]) {
        const parts = WebAssembly.Module.customSections(module, tag);
        if (parts.length !== 1) throw Error("Expected one embedded section: " + tag);
        module = new WebAssembly.Module(parts[0]);
      }
    }
    return;
  }
  if (!/\.(dll|drv|exe)$/i.test(name)) return;
  const pe = bytes.length >= 64 && bytes.readUInt16LE() === 0x5a4d ? bytes.readUInt32LE(60) : 0;
  if (pe < 64 || pe + 26 > bytes.length || bytes.readUInt32LE(pe) !== 0x4550)
    throw Error("Invalid PE image: " + name);
  const x86 = name.startsWith("i386-");
  if (bytes.readUInt16LE(pe + 4) !== (x86 ? 0x14c : 0x8664) ||
      bytes.readUInt16LE(pe + 24) !== (x86 ? 0x10b : 0x20b))
    throw Error("Unexpected PE architecture: " + name);
}

// The same relative names work in a checkout, tarball and installed package.
// npm normalizes package.json when packing. Its integrity belongs to the
// tarball, so leave it out of the per-file hashes.
export function releaseChecksums(root, packed = false) {
  const pkg = JSON.parse(readFileSync(join(root, "package.json"), "utf8"));
  for (const hook of ["preinstall", "install", "postinstall"]) {
    if (pkg.scripts?.[hook] !== undefined) throw Error("Unexpected installation hook: " + hook);
  }
  const documented = documentedAssets(readFileSync(join(root, "README.md"), "utf8"));
  const files = [
    "README.md", "bin/copy-assets.js", "dist/index.js", "dist/style.css",
    ...["dist/assets", "dist/licenses", "dist/types"].flatMap(path => filesUnder(root, path)),
  ].sort();
  // A stale notice can have a valid checksum. Compare with this checkout.
  function checkNotice(name, source) {
    const path = "dist/licenses/" + name;
    if (!files.includes(path)) throw Error("Missing notice: " + path);
    const expected = readFileSync(join(import.meta.dirname, source));
    if (!readFileSync(join(root, path)).equals(expected)) throw Error("Outdated notice: " + path);
  }
  if (files.includes(assets + "process.wasm")) {
    checkNotice("LICENSE", "../LICENSE");
    checkNotice("Pulmu", "../pulmu/LICENSE");
    if (!files.includes(assets + "pulmu-compiler-worker.js"))
      throw Error("Missing Pulmu compiler worker");
  }
  if (files.includes(assets + "vulkan-1.dll"))
    checkNotice("Vulkan-ICD.txt", "../vendor/unkernel/LICENSE");
  if (packed) {
    const allowed = new Set([...files, sums, "package.json"]);
    for (const path of filesUnder(root, ""))
      if (!allowed.has(path)) throw Error("Unexpected file in npm package: " + path);
  }
  const lines = [];
  for (const path of files) {
    if (!lstatSync(join(root, path)).isFile()) throw Error("Expected a regular file: " + path);
    const bytes = readFileSync(join(root, path));
    if (path.startsWith(assets)) {
      const name = path.slice(assets.length);
      if (!documented.delete(name)) throw Error("Undocumented runtime asset: " + name);
      checkImage(name, bytes);
    } else if (path.startsWith("dist/types/") && !path.endsWith(".d.ts")) {
      throw Error("Unexpected type declaration: " + path);
    } else if (/\.(dll|drv|exe|wasm|js)$/i.test(path) && path !== "bin/copy-assets.js" && path !== "dist/index.js") {
      throw Error("Unexpected executable outside runtime assets: " + path);
    }
    lines.push(createHash("sha256").update(bytes).digest("hex") + " *" + path + "\n");
  }
  if (documented.size) throw Error("Missing runtime assets: " + [...documented].join(", "));
  return lines.join("");
}

if (import.meta.main) {
  if (process.argv.length === 3 && process.argv[2] === "--write") {
    writeFileSync(join(import.meta.dirname, sums), releaseChecksums(import.meta.dirname));
  } else if (process.argv.length === 4 && process.argv[2] === "--verify") {
    const root = resolve(process.argv[3]);
    const expected = readFileSync(join(import.meta.dirname, sums), "utf8");
    if (readFileSync(join(root, sums), "utf8") !== expected || releaseChecksums(root, true) !== expected)
      throw Error("Packed files differ from the build");
  } else {
    throw Error("Usage: node release-files.js --write | --verify <unpacked-directory>");
  }
}
