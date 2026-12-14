// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { mkdtemp, readFile, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import test from "node:test";
import { startupReport } from "./windows-startup-profile.mjs";

async function output(t) {
  const dir = await mkdtemp(join(tmpdir(), "execute-startup-"));
  t.after(() => rm(dir, { recursive: true, force: true }));
  return join(dir, "report.json");
}

test("timing mode requires no DevTools profiler", async t => {
  const path = await output(t);
  const report = startupReport("timing", "calculator");
  await report.attach(assert.fail, "worker", "guest");
  report.mark("start");
  report.mark("display");
  await report.save(assert.fail, assert.fail, path);
  const result = JSON.parse(await readFile(path, "utf8"));
  assert.equal(result.marks.start, 0);
  assert.ok(result.marks.display >= 0);
  assert.equal(result.cpu, undefined);
});

test("associate guest samples with a thread and exclude post-display work", async t => {
  const path = await output(t);
  const report = startupReport("profile", "notepad");
  const call = async method => method === "Profiler.stop" ? { profile: {
    nodes: [{ id: 1, callFrame: { url: "http://localhost/process.wasm?private", functionName: "wasm-function[7]" } }],
    samples: [1, 1], timeDeltas: [0, 100000000],
  } } : {};
  report.mark("start");
  await report.attach(call, "worker", "guest");
  const event = { tid: 25, time: performance.timeOrigin + performance.now() };
  report.record({ sessionId: "worker", params: {
    args: [{ value: "Execute startup" }, { value: JSON.stringify(event) }],
  } });
  report.mark("display");
  await report.save(call, async () => ({}), path);
  const result = JSON.parse(await readFile(path, "utf8"));
  assert.equal(result.workers[0].tid, 25);
  assert.equal(result.cpu[0].tid, 25);
  assert.deepEqual(result.cpu[0].wasm, { "process.wasm wasm-function[7]": 1 });
});
