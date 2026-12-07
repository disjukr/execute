import { execFileSync, spawnSync } from "node:child_process";
import { appendFileSync, createReadStream } from "node:fs";
import { createHash } from "node:crypto";
import { setTimeout as sleep } from "node:timers/promises";
import { pathToFileURL } from "node:url";

const packageName = "@disjukr/execute";
const registry = "https://registry.npmjs.org";
const inputs = [
  "lib", "vendor", ".gitmodules", "mise.toml", "package.json",
  "pnpm-lock.yaml", "pnpm-workspace.yaml",
  ".github/workflows/publish-lib.yml", ".github/scripts/execute-nightly.mjs",
  ".github/scripts/execute-nightly.test.mjs",
];

const stable = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)$/;
const semver = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)(?:-([\w.-]+))?$/;
const automatic = /^(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)\.(?:0|[1-9]\d*)-dev\.([1-9]\d*)$/;
const natural = /^[1-9][0-9]*$/;
const sourceCommit = /^[0-9a-f]{40}$/;

/** Compare the numeric base and prerelease identifiers without rounding run numbers. */
function compare(a, b) {
  const aa = semver.exec(a);
  const bb = semver.exec(b);
  if (!aa || !bb) throw new Error("Unexpected npm semver for Execute");
  for (let i = 1; i <= 3; i++) {
    if (aa[i] !== bb[i]) return BigInt(aa[i]) > BigInt(bb[i]) ? 1 : -1;
  }
  if (!aa[4]) return bb[4] ? 1 : 0;
  if (!bb[4]) return -1;

  const left = aa[4].split(".");
  const right = bb[4].split(".");
  for (let i = 0; i < Math.min(left.length, right.length); i++) {
    if (left[i] === right[i]) continue;
    const leftNumber = /^\d+$/.test(left[i]);
    const rightNumber = /^\d+$/.test(right[i]);
    if (leftNumber !== rightNumber) return leftNumber ? -1 : 1;
    if (leftNumber) return BigInt(left[i]) > BigInt(right[i]) ? 1 : -1;
    return left[i] > right[i] ? 1 : -1;
  }
  return Math.sign(left.length - right.length);
}

function context() {
  const run = {
    sha: process.env.GITHUB_SHA,
    id: process.env.GITHUB_RUN_ID,
    number: process.env.GITHUB_RUN_NUMBER,
  };
  checkRun(run);
  return run;
}

function checkRun({ sha, id, number }) {
  if (!sourceCommit.test(sha ?? "") || !natural.test(id ?? "") ||
      !natural.test(number ?? "")) {
    throw new Error("Missing or invalid Actions run metadata");
  }
}

function sameBuild(entry, { sha, id }) {
  return entry?.executeSourceCommit === sha && entry?.executeBuildRun === id;
}

export function planNightly(packument, run) {
  checkRun(run);
  const tags = packument["dist-tags"];
  const base = stable.exec(tags?.latest ?? "");
  const versions = packument.versions;
  if (packument.name !== packageName || !base || !versions || !versions[tags.latest]) {
    throw new Error("The public npm registry must have an existing stable Execute latest");
  }

  const prior = Object.entries(versions).find(([name, entry]) =>
    automatic.exec(name)?.[1] === run.number && sameBuild(entry, run)
  );
  if (prior) {
    const [version] = prior;
    return tags.next === version && compare(version, tags.latest) > 0
      ? { action: "notify", version }
      : { action: "skip", reason: "This run's published build is no longer next" };
  }

  const version = `${base[1]}.${base[2]}.${BigInt(base[3]) + 1n}-dev.${run.number}`;
  // Do not move next backwards, replace a newer manually tagged preview, or
  // republish an existing immutable npm version.
  if (tags.next && compare(tags.next, version) > 0) {
    return { action: "skip", reason: `npm next already points to newer ${tags.next}` };
  }
  if (versions[version]) {
    throw new Error(`Reserved nightly version ${version} belongs to a different build`);
  }
  return { action: "publish", version };
}

export function isHeadBuild(packument, run, version, expectedIntegrity) {
  const entry = packument.versions?.[version];
  const integrity = entry?.dist?.integrity;
  return packument["dist-tags"]?.next === version &&
    typeof integrity === "string" && integrity.startsWith("sha512-") &&
    (!expectedIntegrity || integrity === expectedIntegrity) &&
    sameBuild(entry, run);
}

// npm can accept a publish while its version and dist-tag are still processing.
export async function waitForNightly(read, run, version, expectedIntegrity, {
  timeoutMs = 5 * 60_000, pause = sleep, now = () => performance.now(),
} = {}) {
  const deadline = now() + timeoutMs;
  for (let attempt = 0; ; attempt++) {
    const packument = await read();
    const plan = planNightly(packument, run);
    if (isHeadBuild(packument, run, version, expectedIntegrity) &&
        plan.action === "notify" && plan.version === version) return plan;

    const next = packument["dist-tags"].next;
    const latest = packument["dist-tags"].latest;
    if (compare(latest, version) >= 0 || (next && compare(next, version) > 0)) {
      return { action: "skip", reason: "A newer npm release superseded this build" };
    }
    const remaining = deadline - now();
    if (remaining <= 0) {
      throw new Error(`Cannot confirm that npm next points to ${version} for this exact build`);
    }
    await pause(Math.min(remaining, 2_000 * 2 ** Math.min(attempt, 3)));
  }
}

async function readRegistry() {
  const response = await fetch(`${registry}/@disjukr%2Fexecute`, {
    headers: { "cache-control": "no-cache" },
    signal: AbortSignal.timeout(15_000),
  });
  if (!response.ok) throw new Error(`npm registry HTTP ${response.status}`);
  return response.json();
}

function mainInputsMatch(sha) {
  // Compare the build inputs rather than requiring the literal tip SHA:
  // a subsequent docs-only push would not schedule a replacement build.
  execFileSync("git", ["fetch", "--quiet", "--no-tags", "--no-recurse-submodules", "--depth=1",
    "origin", "refs/heads/main"], { stdio: "inherit" });
  const result = spawnSync("git",
    ["diff", "--quiet", "--ignore-submodules=none", sha, "FETCH_HEAD", "--", ...inputs],
    { stdio: "inherit" });
  if (result.status === 0) return true;
  if (result.status === 1) return false;
  throw result.error ?? new Error("Could not compare the current Execute main build inputs");
}

async function packageIntegrity(path) {
  const digest = createHash("sha512");
  for await (const chunk of createReadStream(path)) digest.update(chunk);
  return "sha512-" + digest.digest("base64");
}

function output(key, value) {
  appendFileSync(process.env.GITHUB_OUTPUT, `${key}=${value}\n`);
}

async function run(mode) {
  const env = context();
  if (mode === "plan") {
    if (!mainInputsMatch(env.sha)) {
      console.log("Skipping a superseded main build");
      return;
    }
    const plan = planNightly(await readRegistry(), env);
    if (plan.action === "skip") {
      console.log(plan.reason);
      return;
    }
    output("action", plan.action);
    output("version", plan.version);
    return;
  }
  const version = process.env.VERSION;
  if (!automatic.test(version ?? "")) throw new Error("Expected an exact dev version");

  if (mode === "publish") {
    if (!mainInputsMatch(env.sha)) {
      console.log("Skipping a superseded main build");
      return;
    }
    const plan = planNightly(await readRegistry(), env);
    if (plan.action === "skip" || plan.version !== version) {
      console.log(plan.reason ?? "The stable release advanced while this build was running");
      return;
    }
    if (plan.action === "publish") {
      const path = `${process.env.RUNNER_TEMP}/disjukr-execute-${version}.tgz`;
      const integrity = await packageIntegrity(path);
      execFileSync("npm", [
        "publish", path, "--registry", registry, "--access", "public", "--tag", "next",
      ], { stdio: "inherit" });
      output("integrity", integrity);
    }
    output("verify", "true");
    return;
  }
  if (mode === "verify") {
    const result = await waitForNightly(readRegistry, env, version, process.env.EXPECTED_INTEGRITY);
    if (result.action === "skip") console.log(result.reason);
    else if (mainInputsMatch(env.sha)) output("notify", "true");
    else console.log("This build was superseded on main before notification");
    return;
  }
  throw new Error(`Unexpected nightly command: ${mode}`);
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  await run(process.argv[2]);
}
