/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync, mkdtempSync, rmSync, writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import {runCommand} from "../../build-tools.js";

if (process.argv.length !== 3) throw Error("Usage: node build-guest.mjs OUTPUT");
const out = resolve(process.argv[2]);
const work = mkdtempSync(join(tmpdir(), "execute-exit-binding-"));
const run = (...args) => runCommand([process.env.ZIG ?? "zig", ...args], work);

function buildImportLibrary(name, exports) {
    writeFileSync(join(work, name + ".def"), "LIBRARY " + name + ".dll\nEXPORTS\n" + exports.join("\n") + "\n");
    run("dlltool", "-m", "i386:x86-64", "-d", name + ".def", "-l", name + ".lib");
}

try {
    mkdirSync(out, {recursive: true});
    const contract = "api-ms-win-core-libraryloader-l1-1-0";
    buildImportLibrary("kernel32", ["ExitProcess"]);
    buildImportLibrary(contract, ["GetModuleHandleW", "FreeLibraryAndExitThread"]);
    for (const [name, flags] of [["exit-control", []], ["exit-binding", ["-DCHECK_COMBINED_EXPORT"]]]) {
        run("cc", "-target", "x86_64-windows-gnu", "-Os", "-Wall", "-Wextra", "-Werror", "-ffreestanding",
            "-fno-builtin", "-fno-stack-protector", ...flags, "-c", join(import.meta.dirname, "guest.c"), "-o", name + ".obj");
        run("lld-link", "/machine:x64", "/subsystem:console", "/nodefaultlib", "/fixed", "/entry:Start",
            "/timestamp:0", name + ".obj", "kernel32.lib", contract + ".lib", "/out:" + join(out, name + ".exe"));
    }
} finally {
    rmSync(work, {recursive: true, force: true});
}
