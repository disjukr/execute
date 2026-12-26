// SPDX-License-Identifier: MIT
// Development only. Every run must prove the contracts of the current sources.
import { spawnSync } from "node:child_process";
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";

const cwd = import.meta.dirname;
const build = join(cwd, "_build");
mkdirSync(build, { recursive: true });
const target = mkdtempSync(join(build, "proof-"));

function run(tool, args) {
  const result = spawnSync(tool, args, { cwd, encoding: "utf8", windowsHide: true });
  if (result.error) throw result.error;
  return { ok: result.status === 0, output: result.stdout + result.stderr };
}

function prove(pkg) {
  const result = run("moon", ["prove", pkg, "--target-dir", target]);
  if (result.ok) {
    process.stdout.write(result.output);
    return;
  }
  // On Windows RC2 passes extended paths to Why3, which tries to create
  // a directory named \\? after successfully emitting WhyML. Use the same
  // WhyML, config and prelude. Never retry an actual failed proof.
  if (process.platform !== "win32" ||
      !/Unix\.EINVAL, "mkdir", "\\+\?"|Sys_error\("\\+\?: Invalid argument"\)/.test(result.output)) {
    throw Error(result.output);
  }
  const verif = join(target, "verif");
  const dir = join(verif, pkg);
  const files = readdirSync(dir).filter(name => name.endsWith(".mlw"));
  if (files.length !== 1) throw Error(result.output);
  const config = readFileSync(join(verif, "why3.conf"), "utf8").replaceAll("//?/", "");
  const data = config.match(/^datadir = "(.+)"\r?$/m)?.[1];
  if (!data) throw Error(result.output);
  const home = dirname(dirname(data));
  const conf = join(dir, "windows.conf");
  writeFileSync(conf, config);
  const report = join(dir, "proof.json");
  const retry = run(join(home, "bin/moonc-prove.exe"), [
    "-prove-whyml", join(dir, files[0]), "-proof-report-output-path", report,
    "-why3-config", conf, "-why3-loadpath",
    process.env.MOON_PROVE_PRELUDE_OVERRIDE || join(home, "lib/prelude_proof"),
  ]);
  const proof = JSON.parse(readFileSync(report, "utf8"));
  if (!retry.ok || proof.result !== "success" || !(proof.summary?.valid > 0)) {
    throw Error(retry.output + JSON.stringify(proof, null, 2));
  }
  console.log(pkg, proof.summary.valid, "goals proved (Windows path normalization)");
}

try {
  prove("x86/flags");
  prove("runtime/memory/bounds");
} finally {
  rmSync(target, { recursive: true, force: true });
}
