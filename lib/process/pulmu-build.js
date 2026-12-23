// SPDX-License-Identifier: MIT
import { appendFileSync, readFileSync, writeFileSync } from "node:fs";
import { join, resolve } from "node:path";
import { runCommand } from "../build-tools.js";

const root = resolve(import.meta.dirname, "../../pulmu");
const read = file => readFileSync(file, "utf8");

function leb(n) {
  const bytes = [];
  do {
    const digit = n & 127;
    n >>>= 7;
    bytes.push(digit | (n ? 128 : 0));
  } while (n);
  return Buffer.from(bytes);
}

// Retain the compiler in the process module so every new thread receives
// the correct version with its normal structured-cloned process image.
export function addPulmuCpu(assets, target = "wasm-gc") {
  runCommand([process.env.MOON ?? "moon", "build", "bridge", "--target", target, "--release", "--deny-warn"], root);
  const compiler = readFileSync(join(root, "_build", target, "release/build/bridge/bridge.wasm"));
  const name = Buffer.from("execute.pulmu");
  const section = Buffer.concat([leb(name.length), name, compiler]);
  appendFileSync(join(assets, "process.wasm"), Buffer.concat([Buffer.of(0), leb(section.length), section]));
}

export function writePulmuRunner(assets) {
  const runtime = ["compiler", "flat", "paged"].map(file =>
    read(join(root, "runtime", file + ".mjs")).replace(/^import .*;\r?$/gm, "").replace(/^export /gm, ""));
  // Workers, desktop fixtures and the synchronous API all load run.js.
  writeFileSync(join(assets, "run.js"), [
    "const createPulmuProcessor = (() => {", ...runtime,
    read(join(import.meta.dirname, "pulmu-runner.js")).replace(/^export /gm, ""),
    "return createProcessor; })();",
    read(join(import.meta.dirname, "../browser/run.js")),
  ].join("\n"));
}
