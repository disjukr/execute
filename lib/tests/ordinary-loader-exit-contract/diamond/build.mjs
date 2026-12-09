/* SPDX-License-Identifier: GPL-2.0-or-later */
import {mkdirSync, mkdtempSync, rmSync, writeFileSync} from "node:fs";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import {runCommand} from "../../../build-tools.js";

if (process.argv.length !== 3) throw Error("Usage: node build.mjs OUTPUT");
const out = resolve(process.argv[2]), work = mkdtempSync(join(tmpdir(), "execute-diamond-"));
const run = (...args) => runCommand([process.env.ZIG ?? "zig", ...args], work);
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
    library("kernel32", ["LoadLibraryW", "GetModuleHandleW", "GetProcAddress", "ExitProcess"]);
    library("msvcrt", ["_cputs"]);
    for (const [id, role, imports] of [["d", "LEAF", []], ["b", "BRANCH_B", ["diamond-d.lib"]],
                                     ["c", "BRANCH_C", ["diamond-d.lib"]],
                                     ["a", "ROOT", ["diamond-b.lib", "diamond-c.lib"]]]) {
        const name = "diamond-" + id;
        cc("graph", name + ".obj", "-D" + role);
        link("/dll", "/dynamicbase", "/entry:Entry", name + ".obj", ...imports,
            "/out:" + join(out, name + ".dll"), "/implib:" + join(work, name + ".lib"));
    }
    cc("control", "control.obj");
    link("/fixed", "/entry:Start", "control.obj", "kernel32.lib", "msvcrt.lib",
        "/out:" + join(out, "diamond-control.exe"));
} finally {
    rmSync(work, {recursive: true, force: true});
}
