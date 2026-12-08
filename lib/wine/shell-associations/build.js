// Explicit standalone probe. Nothing here participates in normal Shell32
// construction, built-in selection, or the app's loader configuration.
import { copyFileSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
import { runCommand } from "../../build-tools.js";
import { buildBuiltins, builtinExports } from "../../process/builtins-pe.js";

const [, , target] = process.argv;
if (!target) throw new Error("usage: node lib/wine/shell-associations/build.js OUTPUT");
const out = resolve(target);
const zig = process.env.ZIG ?? "zig";
const here = import.meta.dirname;
const wine = resolve(here, "../../../vendor/wine");
const work = mkdtempSync(join(tmpdir(), "execute-shell-association-"));
const run = (...args) => runCommand([zig, ...args], work);
const cc = (input, output) => run("cc", "-target", "x86_64-windows-gnu", "-O2", "-ffreestanding",
  "-fno-builtin", "-fno-stack-protector", "-c", input, "-o", output);
function importLibrary(name, entries) {
  writeFileSync(join(work, name + ".def"), "LIBRARY " + name + ".dll\nEXPORTS\n" + entries.join("\n") + "\n");
  run("dlltool", "-m", "i386:x86-64", "-d", name + ".def", "-l", name + ".lib");
}
try {
  mkdirSync(out, { recursive: true });
  buildBuiltins(zig, wine, work); // ABI-identical Execute registry thunks.
  importLibrary("kernel32", builtinExports("kernel32"));
  importLibrary("propsys", ["PSGetPropertyDescriptionListFromString"]);
  importLibrary("shell32", ["AssocGetPropListForExt @778 NONAME"]);
  cc(join(here, "shell-associations.c"), "shell-associations.obj");
  run("lld-link", "/machine:x64", "/dll", "/noentry", "/nodefaultlib", "/dynamicbase",
    "/out:shell32.dll", "/def:shell32.def", "shell-associations.obj", "guest-gui.obj",
    "propsys.lib", "kernel32.lib");
  cc(resolve(here, "../../tests/shell-associations/fixture.c"), "fixture.obj");
  run("lld-link", "/machine:x64", "/subsystem:console", "/entry:start", "/fixed", "/nodefaultlib",
    "/out:shell-association.exe", "fixture.obj", "shell32.lib", "kernel32.lib");
  for (const file of ["shell32.dll", "shell-association.exe"])
    copyFileSync(join(work, file), join(out, file));
} finally {
  rmSync(work, { recursive: true, force: true });
}
