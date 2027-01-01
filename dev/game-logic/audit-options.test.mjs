// SPDX-License-Identifier: MIT
import test from "node:test";
import assert from "node:assert/strict";
import {auditOptions} from "./audit-options.mjs";

test("A01 audits propagate the requested compiler and use separate outputs",()=>{
  const paths=["--compiler","build/new runtime","--out","build/new sample"];
  for(const kind of ["runs","auto","calls"]) {
    const {out,compiler}=auditOptions(kind,paths);
    assert.equal(out,"build/new sample");
    assert.equal(compiler,"build/new runtime");
  }
  const cached=auditOptions("runs",[]).compiler;
  assert.equal(cached,"build/wasm-compare/compiler.wasm");
  for(const kind of ["auto","calls"]) {
    assert.equal(auditOptions(kind,[]).compiler,undefined);
    assert.equal(auditOptions(kind,["--cached","--shared"]).compiler,cached);
    assert.throws(()=>auditOptions(kind,["--cached",...paths]),/Choose one/);
  }
});

test("a saved A01 series never starts a new measurement",()=>{
  const file="build/previous/a01-runs.json";
  assert.equal(auditOptions("runs",[file]).report,file);
  assert.throws(()=>auditOptions("runs",[file,"other.json"]),/one input/);
  assert.throws(()=>auditOptions("runs",[file,"--out","build/next"]),/one input/);
});
