/* SPDX-License-Identifier: GPL-2.0-or-later */
import assert from "node:assert/strict";
import {readFileSync} from "node:fs";
import {join} from "node:path";
import {runInThisContext} from "node:vm";

const [runtime, fixtures, mode = "--stock-missing", ...extra] = process.argv.slice(2);
if (!runtime || !fixtures || extra.length || !["--stock-missing", "--expect-bound"].includes(mode))
    throw Error("Usage: node check-guest.mjs RUNTIME_DIRECTORY FIXTURE_DIRECTORY [--stock-missing|--expect-bound]");
const read = name => readFileSync(join(runtime, "assets", name));
const control = readFileSync(join(fixtures, "exit-control.exe"));
const probe = readFileSync(join(fixtures, "exit-binding.exe"));
const contract = "api-ms-win-core-libraryloader-l1-1-0.dll";
const expected = ["kernel32.dll!ExitProcess", contract + "!GetModuleHandleW"].sort();

function imports(pe) {
    const coff = pe.readUInt32LE(0x3c);
    assert.equal(pe.readUInt32LE(coff), 0x4550);
    assert.equal(pe.readUInt16LE(coff + 4), 0x8664);
    const optional = coff + 24;
    assert.equal(pe.readUInt16LE(optional), 0x20b);
    const sections = optional + pe.readUInt16LE(coff + 20);
    const offset = rva => {
        for (let i = 0; i < pe.readUInt16LE(coff + 6); i++) {
            const section = sections + i * 40;
            const start = pe.readUInt32LE(section + 12);
            if (rva >= start && rva - start < pe.readUInt32LE(section + 16))
                return pe.readUInt32LE(section + 20) + rva - start;
        }
        throw Error("Import outside authored image");
    };
    const text = at => pe.toString("ascii", at, pe.indexOf(0, at));
    const result = [];
    for (let entry = offset(pe.readUInt32LE(optional + 120)); pe.readUInt32LE(entry + 12); entry += 20) {
        const dll = text(offset(pe.readUInt32LE(entry + 12))).toLowerCase();
        for (let lookup = offset(pe.readUInt32LE(entry)); ; lookup += 8) {
            const value = pe.readBigUInt64LE(lookup);
            if (!value) break;
            assert.equal(value >> 63n, 0n, "Fixture expects only named imports");
            result.push(dll + "!" + text(offset(Number(value)) + 2));
        }
    }
    return result.sort();
}

assert.deepEqual(imports(control), expected);
assert.deepEqual(imports(probe), [...expected, contract + "!FreeLibraryAndExitThread"].sort());
const runtimeJs = ["process-services.js", "pe.js", "api-set-schema.js", "run.js"].map(name => read(name).toString());
const run = runInThisContext([...runtimeJs, "runExecutable"].join("\n"));
const module = new WebAssembly.Module(read("process.wasm"));
const libraries = { "kernelbase.dll": read("kernelbase.dll") };
const invoke = (image, leaf) => run(module, image, () => {}, {libraries, imagePath: "C:\\ExitBinding\\" + leaf});
assert.equal(invoke(control, "exit-control.exe"), 42);
console.log("AMD64 control bound GetModuleHandleW through the loader API-set and exited with 42.");
if (mode === "--expect-bound") {
    assert.equal(invoke(probe, "exit-binding.exe"), 42);
    console.log("Additional eager binding succeeded; the API itself was not called.");
} else {
    assert.throws(() => invoke(probe, "exit-binding.exe"), error => {
        const summary = "Missing export FreeLibraryAndExitThread in " + contract +
            " (loaded from kernelbase.dll), imported by C:\\ExitBinding\\exit-binding.exe";
        assert.equal(error.message, summary);
        console.log(error.message);
        return true;
    });
    console.log("Stock rejection names the sole added eager import.");
}
