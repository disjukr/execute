import assert from "node:assert/strict";
import test from "node:test";
import { isHeadBuild, planNightly } from "./execute-nightly.mjs";

const run = {
  sha: "a".repeat(40),
  id: "3475475475",
  number: "121",
};
const published = {
  executeSourceCommit: run.sha,
  executeBuildRun: run.id,
  dist: { integrity: "sha512-fixture" },
};
function packument(latest = "0.1.5", next, extra = {}) {
  return {
    name: "@disjukr/execute",
    "dist-tags": { latest, next },
    versions: { [latest]: {}, ...extra },
  };
}

test("uses latest stable, not next, to derive the next patch and run number", () => {
  assert.deepEqual(planNightly(packument(), run), {
    action: "publish", version: "0.1.6-dev.121",
  });
  assert.deepEqual(planNightly(packument("0.1.6"), run), {
    action: "publish", version: "0.1.7-dev.121",
  });
  assert.deepEqual(planNightly(packument("0.1.5", "0.1.6-dev.99"), run), {
    action: "publish", version: "0.1.6-dev.121",
  });
});

test("leaves a newer next or explicit release candidate alone", () => {
  for (const current of ["0.1.6-dev.122", "0.1.6-rc.1", "0.2.0-beta.1"]) {
    assert.equal(planNightly(packument("0.1.5", current), run).action, "skip");
  }
});

test("retry notifies the already-published exact build without republishing", () => {
  const version = "0.1.6-dev.121";
  const manifest = packument("0.1.5", version, { [version]: published });
  assert.deepEqual(planNightly(manifest, run), { action: "notify", version });
  assert.ok(isHeadBuild(manifest, run, version));
  assert.ok(isHeadBuild(manifest, run, version, published.dist.integrity));
  assert.equal(isHeadBuild(manifest, run, version, "sha512-wrong"), false);
  assert.equal(isHeadBuild(manifest, { ...run, sha: "b".repeat(40) }, version), false);
  assert.equal(isHeadBuild(manifest, { ...run, id: "9" }, version), false);
  assert.equal(isHeadBuild(packument("0.1.5", version, {
    [version]: { ...published, dist: {} },
  }), run, version), false);
});

test("a previously-published run does not republish after stable or next advances", () => {
  const version = "0.1.6-dev.121";
  const oldVersion = { [version]: published };
  assert.equal(planNightly(packument("0.1.5", "0.1.6-dev.122", oldVersion), run).action, "skip");
  assert.equal(planNightly(packument("0.1.6", version, oldVersion), run).action, "skip");
});

test("reserved version from a different source or workflow run errors", () => {
  const version = "0.1.6-dev.121";
  for (const other of [
    { ...published, executeBuildRun: "9" },
    { ...published, executeSourceCommit: "b".repeat(40) },
  ]) {
    assert.throws(() => planNightly(packument("0.1.5", version, {
      [version]: other,
    }), run), /belongs to a different build/);
  }
});

test("bad npm latest and invalid run input fail closed", () => {
  assert.throws(() => planNightly(packument("0.1.5-dev.9"), run), /stable Execute latest/);
  assert.throws(() => planNightly(packument(), { ...run, sha: "bad" }), /Actions run metadata/);
});
