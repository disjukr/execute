import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";
import {assertExactSamples,utcSamples} from "./clock-assertions.mjs";

const [runtime,fixture,mode]=process.argv.slice(2);
assert.ok(runtime&&fixture&&(mode===undefined || mode==="--expect-missing-export"),
  "usage: node lib/tests/guest-utc-filetime/check.mjs RUNTIME_BUILD FIXTURE_BUILD [--expect-missing-export]");
const asset=name=>readFileSync(join(runtime,"assets",name));
const run=runInThisContext(["process-services.js","pe.js","api-set-schema.js","run.js"].map(n=>asset(n))
  .concat("runExecutable").join("\n"));
const module=new WebAssembly.Module(asset("process.wasm"));
const images=["guest-utc-filetime.exe","guest-utc-filetime-apiset.exe"]
  .map(name=>readFileSync(join(fixture,name)));
let stdout="";
const decoder=new TextDecoder();
const execute=(image,commandLine)=>run(module,image,chunk=>stdout+=decoder.decode(chunk,{stream:true}),{
  libraries:{"kernelbase.dll":asset("kernelbase.dll")},commandLine,
});
if (mode) {
  for (const image of images)
    assert.throws(()=>execute(image),/Missing export (?:NtQuerySystemTime|GetSystemTime|GetSystemTimeAsFileTime).*dll/);
  assert.equal(stdout,"");
  console.log("Known red: earlier compact guest lacks an eager UTC system-time import");
} else {
  const original=Date.now;
  try {
    for (const image of images) {
      stdout="";
      const times=[];
      Date.now=()=>{const value=Date.UTC(2024,1,29,23,58,59,987)+times.length;times.push(value);return value;};
      assert.equal(execute(image),42);
      assertExactSamples(utcSamples(stdout),times);
    }
    stdout="";
    Date.now=()=>-11644473600001;
    assert.equal(execute(images[0],"!"),42);
    assert.equal(stdout,"");
  } finally {Date.now=original;}
  console.log("AMD64 checked FILETIME, kernel32/API-set aliases and UTC Gregorian leap-date conversion share the real clock boundary");
}
