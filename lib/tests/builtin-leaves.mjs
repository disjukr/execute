// SPDX-License-Identifier: MIT
import assert from "node:assert/strict";
import { runInNewContext } from "node:vm";
import { pulmuImageKey } from "../browser/pe.js";
import { linkedExports } from "../process/builtins-pe.js";
import { compilePulmu } from "../pulmu/compile.js";
import { createPulmuPacks } from "../pulmu/packs.js";
import { pulmuFunctionKey } from "../pulmu/training.js";

export async function checkPulmuPacks(read) {
  const report = JSON.parse(read("tests/pulmu-libraries.json"));
  const manifest = JSON.parse(runInNewContext(read("assets/server-worker.js")+"\nJSON.stringify(pulmuManifest)",{importScripts() {}}));
  assert.deepEqual(report.manifest,manifest);
  const assets = new Set();
  const reads = [];
  const packs = createPulmuPacks(manifest,name => {
    assert.ok(!assets.has(name));
    assets.add(name);
    return new Response(read("assets/"+name));
  },event => reads.push(event));
  // Every preferred entry must be usable without a supplementary read.
  for (const {key,functions} of report.images)
    for (const {rva,preferred} of functions) if (preferred) assert.ok(await packs.find(key,rva));
  assert.ok(reads.every(event => !event.extra));
  let checked = 0, direct = 0, inline = 0, packed = 0, linked = 0, branching = 0, continued = 0;
  let sampled = 0, trained = 0, fallthroughs = 0;
  for (const {name,key,embedded,functions,counts} of report.images) {
    const bytes = embedded ? undefined : read("assets/"+name);
    if (bytes) assert.equal(pulmuImageKey(bytes),key);
    const image = bytes && linkedExports(bytes);
    // Rebuilding unchanged DLLs must not put the wall clock or a
    // build-directory-dependent CodeView identifier into profile keys.
    if (image) {
      const nt = bytes.readUInt32LE(60);
      const timestamp = bytes.readUInt32LE(nt+8);
      const debug = nt+24+112+6*8; // PE32+ debug directory
      if (timestamp) {
        assert.equal(bytes.readUInt32LE(debug+4),28,name);
        const entry = image.offset(bytes.readUInt32LE(debug));
        assert.equal(bytes.readUInt32LE(entry+12),16,name); // IMAGE_DEBUG_TYPE_REPRO
        assert.equal(bytes.readUInt32LE(entry+4),timestamp,name);
      }
    }
    assert.equal(functions.length,counts.candidates);
    let covered = 0;
    for (const fn of functions) {
      if (fn.route === "packed") covered = Math.max(covered,fn.rva+fn.span);
      else if (fn.rva >= covered) assert.equal(packs.range(key,fn.rva),undefined,name+" + "+fn.rva);
      if (fn.interior) {
        const owner = functions.find(f => f.rva === fn.interior.owner);
        assert.ok(owner && fn.rva > owner.rva && fn.rva < owner.end && fn.end === owner.end);
        assert.equal(fn.rva-owner.rva,fn.interior.offset);
        if (image) assert.equal(owner.functionKey,pulmuFunctionKey(name,image,owner));
      }
      if (fn.route === "unsupported") continue;
      ++checked;
      if (fn.route === "direct") ++direct;
      if (fn.route === "inline") ++inline;
      if (fn.route !== "packed") continue;
      ++packed;
      const entry = await packs.find(key,fn.rva);
      assert.ok(entry && fn.steps > 1, name+" + "+fn.rva);
      assert.equal(entry.source.length,fn.span);
      assert.ok(fn.span <= 4096);
      assert.equal(entry.linked,!!fn.linked);
      if (image) assert.ok(image.code(fn.rva,fn.rva+fn.span).equals(entry.source));
      if (fn.layout) {
        assert.ok(fn.layout.length > 0 && fn.layout.length <= fn.span && fn.layout.fallthroughs > 0);
        assert.ok(fn.layout.trained || fn.layout.bytes <= 0);
        if (fn.layout.trained) ++trained;
        else ++sampled;
        fallthroughs += fn.layout.fallthroughs;
      }
      if (fn.linked) {
        const target = functions.find(f => f.rva === fn.linked.rva);
        assert.equal(fn.linked.span,target.span);
        assert.ok(target.returns && fn.linked.returned > fn.instructions && fn.linked.returned <= fn.steps);
        if (fn.linked.branching) ++branching;
        else assert.equal(fn.linked.returned,fn.instructions+target.instructions);
        if (fn.linked.continued) {
          const {offset,steps} = fn.linked.continued;
          assert.equal(fn.calls[0][0]+5,fn.rva+offset);
          assert.ok(fn.rva+fn.span <= fn.end && offset < fn.span);
          assert.ok(steps > 0 && fn.instructions+steps < fn.steps);
          ++continued;
        }
        assert.ok(fn.outputBytes < fn.linked.separate);
        assert.deepEqual(WebAssembly.Module.imports(await entry.compile()).map(i=>i.name),["memory","page"]);
        ++linked;
      }
    }
  }
  assert.equal(checked,report.totals.verified);
  assert.ok(report.totals.dataSamples > 0);
  const ucrt = report.images.find(image => image.name === "ucrtbase.dll");
  for (const symbol of ["copysign","copysignf","_set_app_type"]) {
    const fn = ucrt.functions.find(f => f.names.includes(symbol));
    assert.equal(fn.route,"packed",symbol);
    assert.equal(fn.steps,fn.instructions,symbol);
  }
  assert.equal(sampled,report.totals.layouts.sampled);
  assert.equal(trained,report.totals.layouts.trained);
  assert.equal(fallthroughs,report.totals.layouts.fallthroughs);
  assert.ok(trained + sampled <= report.totals.layouts.verified);
  assert.equal(linked,report.totals.calls.selected);
  assert.equal(branching,report.totals.calls.branching.selected);
  assert.equal(continued,report.totals.calls.continuations.selected);
  assert.ok(continued <= report.totals.calls.continuations.complete);
  assert.ok(branching <= report.totals.calls.branching.complete);
  assert.ok(linked > 0 && linked <= report.totals.calls.complete);
  for (const [name,count] of [["kernel32.dll",2],["ntdll.dll",5]]) {
    const image = report.images.find(i => i.name === name);
    const accessors = image.functions.filter(fn => fn.route === "inline");
    assert.equal(accessors.length,count);
    for (const fn of accessors) {
      assert.equal(fn.steps,fn.instructions);
      assert.equal(fn.returns,1);
    }
  }
  assert.ok(direct >= 30 && inline === 12 && packed > 0);
  assert.equal(assets.size,new Set(reads.map(e=>e.name)).size);
  for (const file of manifest.files) {
    if (file.size === 4) continue; // All bodies in the group were preferred.
    const used = reads.filter(e=>e.name === file.name);
    assert.equal(used.reduce((n,e)=>n+e.compressed,0),file.compressed);
    assert.equal(used.reduce((n,e)=>n+e.size,0),file.size);
    for (const event of used) {
      assert.equal(event.extra,file.extra === undefined);
      assert.ok(event.elapsed >= 0);
    }
  }
  assert.equal(manifest.files.reduce((n,f)=>n+f.compressed,0),report.totals.compressed);
  console.log("Checked",packed,"lazy Pulmu entries across",assets.size,"packs");
}

// Check the packaged worker itself. A linker layout change must not
// silently drop a function or leave stale code from a previous DLL.
export function checkPrecompiledCrt(read) {
  const libraries = runInNewContext(read("assets/server-worker.js")+"\nprecompiledLibraries",{importScripts() {}});
  const crt = read("assets/ucrtbase.dll");
  const entries = libraries[pulmuImageKey(crt)];
  const compiler = new WebAssembly.Instance(new WebAssembly.Module(read("assets/pulmu.wasm"))).exports;
  const names = new Set(["strlen","wcslen","strcmp","wcscmp","memcmp"]);
  const found = new Set();
  for (const {rva,bytes} of linkedExports(crt).codeExports(names)) {
    const entry = entries[rva];
    assert.ok(entry, "Missing packaged CRT function at RVA " + rva);
    const {span, wasm} = compilePulmu(compiler,bytes,0,{tier:"aot",rva});
    assert.deepEqual(Buffer.from(entry.source), bytes.subarray(0,span));
    assert.deepEqual(Buffer.from(entry.wasm,"base64"), Buffer.from(wasm));
    found.add(rva);
  }
  assert.equal(found.size,names.size);
}

// All code and data below belong to a disposable Execute Wasm instance.
// The heap fixture returns 4 if RtlSizeHeap stops returning the actual size.
function sizeThunk(core, images) {
  const gate = core.heap_service_gate(2);
  const expected = Buffer.alloc(12);
  expected.writeUInt16LE(0xb848);
  expected.writeBigUInt64LE(gate, 2);
  expected.writeUInt16LE(0xe0ff, 10);
  for (const {base, size} of images) {
    for (let rva = 0; rva < size; rva += 4096) {
      const code = core.linearCode(base + BigInt(rva), 4096n);
      if (!code) continue;
      const page = Buffer.from(core.memory.buffer, Number(code), 4096);
      const at = page.indexOf(expected);
      if (at >= 0) return {base, gate, pc:base+BigInt(rva+at), stub:page.subarray(at, at+12)};
    }
  }
  assert.fail("Missing the embedded heap size thunk");
}

export async function checkBuiltinLeaves(run, module, exe) {
  async function execute(mode) {
    // Run the shared CPU with a single worker and no dynamic modules.
    const empty = () => {};
    const execution = {attach:empty, beginMapping:empty, endMapping:empty, release:empty,
      acquire:empty, checkpoint:empty};
    const images = [];
    let hits, charged, before, probe, gatePage;
    const jit = {
      publish:empty, request:empty, retire:empty, hasNotifications:() => false,
      pulmu:{
        image(core, image) { if (!image.main) images.push(image); },
        forget:empty,
        report(core) {
          hits = core.builtinLeafCalls();
          charged = core.threadInstructionCharge();
        },
      },
      install(core) {
        if (before !== undefined) return;
        if (mode !== "cold") {
          // Reach a verified call before changing the mapping or its bytes.
          while (!core.builtinLeafCalls()) assert.equal(core.step(), 0);
        }
        before = core.builtinLeafCalls();
        const {base, gate, pc, stub} = sizeThunk(core, images);
        if (mode === "protect") {
          // Revoke execute access after a verified service has warmed the
          // translation. A stale hit would run the service before faulting.
          probe = core;
          gatePage = gate & ~4095n;
          // Borrow space from the image name in this disposable instance.
          const packet = core.imageNameVA();
          const original = [0n,8n,16n].map(offset => core.gather(packet,offset,8));
          core.scatter(packet,0n,8,gatePage);
          core.scatter(packet,8n,8,4096n);
          assert.equal(core.NtProtectVirtualMemory(-1n,packet,packet+8n,2,packet+16n),0);
          original.forEach((value,i) => core.scatter(packet,BigInt(i*8),8,value));
        }
        if (core.pulmuLeaf && mode === "live") {
          // A separate frame in this disposable instance lets us split
          // the thunk at every instruction, independent of scheduling.
          assert.equal(core.pulmuLeafTarget(pc),gate);
          const frame = core.memory.grow(1n) * 65536n;
          const words = new BigUint64Array(core.memory.buffer,Number(frame),128);
          for (const budget of [1n,2n,3n,4n]) {
            words.fill(42n);
            words[16] = pc;
            const expected = words.slice();
            expected[0] = gate;
            expected[16] = budget === 1n ? pc+10n : budget === 2n ? gate : gate+1n;
            expected[124] = budget < 3n ? 0n : 11n;
            assert.equal(core.pulmuLeaf(frame,pc & ~4095n,0n,0n,budget),budget < 3n ? budget : 3n);
            assert.deepEqual(words,expected);
          }
          before = core.builtinLeafCalls();
        }
        if (mode === "unload" || mode === "cold") core.unbindBuiltinLeaves(base);
        if (mode === "stub") stub[2] ^= 1; // target is now the RET
        if (mode === "gate") {
          const at = core.linearCode(gate, 2n);
          assert.ok(at);
          const pair = new Uint8Array(core.memory.buffer, Number(at), 2);
          assert.deepEqual([...pair], [0xcc, 0xc3]);
          pair[0] = 0x90; // the service no longer fires
        }
        if (core.pulmuLeaf && mode !== "live") assert.equal(core.pulmuLeafTarget(pc),0n);
      },
    };
    if (mode === "protect") {
      await assert.rejects(async () => run(module, exe, empty, {execution, jit}), {ntstatus:0xc0000005});
      assert.equal(probe.pc() & ~4095n,gatePage);
      assert.equal(probe.builtinLeafCalls(),before);
      return;
    }
    const result = await run(module, exe, empty, {execution, jit});
    assert.notEqual(before, undefined);
    if (mode === "cold" || mode === "unload") assert.equal(hits, before);
    if (mode === "live") assert.ok(hits > before);
    assert.equal(result, mode === "stub" || mode === "gate" ? 4 : 42, mode);
    return charged;
  }
  const charged = await execute("cold");
  assert.ok(charged > 0n);
  assert.equal(await execute("live"), charged);
  assert.equal(await execute("unload"), charged);
  await execute("stub");
  await execute("gate");
  if (WebAssembly.Module.exports(module).some(x => x.name === "pulmuLeaf")) await execute("protect");
}
