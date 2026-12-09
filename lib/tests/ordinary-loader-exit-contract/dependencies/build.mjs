/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync, mkdtempSync, rmSync, writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import {runCommand} from "../../../build-tools.js";

if (process.argv.length !== 3) throw Error("Usage: node build.mjs OUTPUT");
const out = resolve(process.argv[2]), work = mkdtempSync(join(tmpdir(), "execute-release-deps-"));
const run = (...args) => runCommand([process.env.ZIG ?? "zig", ...args], work);
const contract = "api-ms-win-core-libraryloader-l1-1-0";
function library(name, exports) {
    writeFileSync(join(work, name + ".def"), "LIBRARY " + name + ".dll\nEXPORTS\n" + exports.join("\n") + "\n");
    run("dlltool", "-m", "i386:x86-64", "-d", name + ".def", "-l", name + ".lib");
}
function cc(name, object, ...extra) {
    run("cc", "-target", "x86_64-windows-gnu", "-Os", "-Werror", "-Wall", "-Wextra",
        "-ffreestanding", "-fno-builtin", "-fno-stack-protector", ...extra,
        "-c", join(import.meta.dirname, name + ".c"), "-o", object);
}
const link = (...args) => run("lld-link", "/machine:x64", "/subsystem:console", "/nodefaultlib", "/timestamp:0", ...args);
try {
    mkdirSync(out, {recursive: true});
    library("kernel32", ["GetCurrentProcessId", "GetCommandLineW", "LoadLibraryW", "GetModuleHandleW", "GetProcAddress",
        "CreateThread", "WaitForSingleObject", "GetExitCodeThread", "CloseHandle", "ExitProcess", "ExitThread"]);
    library("msvcrt", ["_cputs"]);
    library(contract, ["FreeLibraryAndExitThread"]);
    cc("pair", "b.obj");
    link("/dll", "/dynamicbase", "/entry:Entry", "b.obj", "/out:" + join(out, "dependency-b.dll"),
        "/implib:" + join(work, "dependency-b.lib"));
    cc("pair", "a.obj", "-DROOT_MODULE");
    link("/dll", "/dynamicbase", "/entry:Entry", "a.obj", "dependency-b.lib",
        "/out:" + join(out, "dependent-a.dll"), "/implib:" + join(work, "dependent-a.lib"));
    for (const [name, flags] of [["deps-exit-control", []], ["deps-combined", ["-DCOMBINED"]]]) {
        cc("control", name + ".obj", ...flags);
        link("/fixed", "/entry:Start", name + ".obj", "kernel32.lib", "msvcrt.lib", contract + ".lib",
            "/out:" + join(out, name + ".exe"));
    }
} finally {
    rmSync(work, {recursive: true, force: true});
}
